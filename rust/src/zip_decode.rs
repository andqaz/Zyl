//! Пакетная распаковка файлов ZIP в закрытое дерево распаковки.
//! Главный поток проверяет заголовки и общий лимит, работники используют
//! обычный Sink для проверки путей, записи без замены и установки времени.
#[cfg(windows)]
use crate::zip_iocp::Writes;
use crate::{containers::Sink, member_meta::MemberMeta};
use anyhow::{Result, ensure};
use std::{
    collections::VecDeque,
    sync::mpsc::{self, Receiver},
};
use std::{
    io::{self, Read},
    path::{Path, PathBuf},
};
use zyl_codecs::{bufread::DeflateDecoder, crc32::Hasher};

/// Число соседних записей Store и DEFLATE на одну задачу NTFS.
#[cfg(windows)]
pub(super) const MIXED_GROUP: usize = 8;
const LIMIT: u64 = 32 << 20;
// В очереди храним только упакованные данные. Даже при глубоком
// упреждающем чтении расход ограничен независимо от длины архива.
const MIXED_READ_AHEAD: u64 = 128 << 20;
const GROUP_OUTPUT: u64 = 8 << 20;
// Только одна крупная запись в очереди может занять расширенный буфер.
// Параллельные соседи продолжают распаковываться потоком.
const LARGE_OUTPUT: u64 = DeflateDecoder::MAX_BUFFERED as u64;
const SMALL_ENTRY: u64 = 128 << 10;

struct Job {
    name: String,
    meta: MemberMeta,
    size: u64,
    crc: u32,
    stored: bool,
    packed: Vec<u8>,
}

struct Checked<'a> {
    input: DeflateDecoder<&'a [u8]>,
    hash: Hasher,
}

impl Read for Checked<'_> {
    fn read(&mut self, buffer: &mut [u8]) -> io::Result<usize> {
        let n = self.input.read(buffer)?;
        self.hash.update(&buffer[..n]);
        Ok(n)
    }
}

impl Job {
    // CRC отбрасывает заведомо разные записи. Совпадение подтверждаем
    // сравнением всего сжатого потока, включая его длину.
    fn same_deflate(&self, other: &Self) -> bool {
        !self.stored
            && !other.stored
            && self.crc == other.crc
            && self.size == other.size
            && self.packed == other.packed
    }

    fn run(
        &self,
        copies: &[Self],
        sink: &mut Sink<'_>,
        buffer: &mut Vec<u8>,
        buffered: bool,
        #[cfg(windows)] writes: Option<&mut Writes>,
    ) -> Result<()> {
        if self.stored {
            // Сырой поток не проходит через обычный проверяющий читатель ZIP.
            ensure!(self.packed.len() as u64 == self.size, "invalid Store size");
            ensure!(
                zyl_codecs::crc32::hash(&self.packed) == self.crc,
                "ZIP checksum mismatch"
            );
            return sink.write_file_slice(&self.name, self.meta, &self.packed);
        }
        if buffered {
            #[cfg(windows)]
            let direct = writes.is_none();
            #[cfg(not(windows))]
            let direct = true;
            if direct
                && copies.is_empty()
                && let Some(data) = DeflateDecoder::stored_slice(&self.packed)
            {
                ensure!(data.len() as u64 == self.size, "invalid DEFLATE size");
                ensure!(
                    zyl_codecs::crc32::hash(data) == self.crc,
                    "ZIP checksum mismatch"
                );
                return sink.write_file_slice(&self.name, self.meta, data);
            }
            DeflateDecoder::decode_buffered(&self.packed, self.size as usize, buffer)?;
            ensure!(
                zyl_codecs::crc32::hash(buffer) == self.crc,
                "ZIP checksum mismatch"
            );
            if !copies.is_empty() {
                // Каждая запись получает собственный файл и метаданные.
                sink.write_file_slice(&self.name, self.meta, buffer)?;
                for copy in copies {
                    sink.write_file_slice(&copy.name, copy.meta, buffer)?;
                }
                return Ok(());
            }
            #[cfg(not(windows))]
            return sink.write_file_slice(&self.name, self.meta, buffer);
            #[cfg(windows)]
            return sink.write_verified_zip(&self.name, self.meta, buffer, writes);
        }
        let mut reader = Checked {
            input: DeflateDecoder::with_buffer(self.packed.as_slice(), std::mem::take(buffer)),
            hash: Hasher::new(),
        };
        sink.entry(&self.name, false, self.size, self.meta, &mut reader)?;
        let (remaining, output) = reader.input.into_parts();
        ensure!(remaining.is_empty(), "trailing ZIP data");
        *buffer = output;
        ensure!(reader.hash.finalize() == self.crc, "ZIP checksum mismatch");
        Ok(())
    }
}

struct Pending {
    packed: u64,
    count: usize,
    expanded: u64,
    result: Receiver<Result<()>>,
}

pub(super) struct Batch {
    jobs: VecDeque<Pending>,
    bytes: u64,
    budget: u64,
    group: Vec<Job>,
    root: PathBuf,
    group_bytes: u64,
    expanded: u64,
    window: crate::zip_schedule::Window,
    group_limit: u64,
    group_entries: usize,
    single_entry: u64,
    grouped: bool,
    cross_directory: bool,
    #[cfg(windows)]
    iocp: bool,
    #[cfg(windows)]
    parent: Option<(PathBuf, crate::output::platform::SharedParent)>,
    #[cfg(windows)]
    staging: Option<Vec<Job>>,
    #[cfg(windows)]
    staged_bytes: u64,
}

impl Batch {
    pub(super) fn new(small_tree: bool, cpus: usize, entries: usize) -> Self {
        // На малом пуле соседние файлы одного каталога переиспользуют
        // дескриптор и выходной буфер. На широком важнее загрузить все ядра.
        let coalesce = !small_tree && (3..=4).contains(&cpus);
        Self {
            jobs: VecDeque::new(),
            bytes: 0,
            budget: if small_tree {
                (cpus as u64 * (512 << 10)).clamp(2 << 20, 8 << 20)
            } else if cpus >= 3 {
                MIXED_READ_AHEAD
            } else {
                6 << 20
            },
            group: Vec::new(),
            root: PathBuf::new(),
            group_bytes: 0,
            expanded: 0,
            window: crate::zip_schedule::Window::new(cpus, small_tree),
            // На NTFS длинная серия соседних имён иначе достаётся одному
            // работнику. Оставляем достаточно файлов для повторного открытия
            // относительно одного дескриптора каталога.
            group_entries: if cfg!(unix) && entries < 1024 && cpus >= 4 {
                // Короткий каталог должен занять несколько работников.
                entries.div_ceil(cpus).clamp(8, 64)
            } else if cfg!(windows) && cpus >= 8 && (128..1024).contains(&entries) {
                // Мелкие файлы одной папки конкурируют за индекс NTFS.
                // Группы до 64 записей уменьшают число одновременных открытий.
                64
            } else if cfg!(windows) && !small_tree && cpus >= 4 {
                16
            } else {
                128
            },
            group_limit: if coalesce {
                GROUP_OUTPUT
            } else if small_tree {
                512 << 10
            } else {
                1 << 20
            },
            single_entry: if coalesce { GROUP_OUTPUT } else { SMALL_ENTRY },
            grouped: cpus >= 2,
            cross_directory: false,
            #[cfg(windows)]
            parent: None,
            #[cfg(windows)]
            staging: None,
            #[cfg(windows)]
            staged_bytes: 0,
            // На локальном NTFS цена привязки каждого файла к порту
            // может превышать выигрыш от перекрытия записи.
            #[cfg(windows)]
            iocp: std::env::var_os("ZYL_ZIP_IOCP").is_some_and(|v| v == "1"),
        }
    }

    /// При наличии второго работника перекрываем чтение и запись коротких файлов.
    pub(super) fn eligible(&self, size: u64, packed: u64) -> bool {
        (self.grouped || size > SMALL_ENTRY)
            && packed <= LIMIT
            && (size <= 64 << 20 || (cfg!(feature = "native-deflate") && size <= LARGE_OUTPUT))
    }

    /// Принимает только уже проверенный локальный заголовок и ограниченный поток.
    pub(super) fn push(
        &mut self,
        scope: &rayon::ScopeFifo<'_>,
        sink: &mut Sink<'_>,
        name: String,
        meta: MemberMeta,
        crc: u32,
        entry: &mut zip::ZipFile<'_>,
    ) -> Result<()> {
        crate::control::checkpoint()?;
        let size = entry.size();
        let len = entry.compressed_size();
        ensure!(entry.is_file() && self.eligible(size, len));
        let root = sink.reserve_zip(size)?;
        if self.root.as_os_str().is_empty() {
            self.root = root.to_owned();
        }
        #[cfg(windows)]
        let stage = self.staging.is_some() && size <= SMALL_ENTRY && len <= SMALL_ENTRY;
        #[cfg(not(windows))]
        let stage = false;
        if !stage {
            #[cfg(windows)]
            self.drain_staging(scope)?;
            self.prepare(scope, &name, size, len)?;
        }
        let mut packed = vec![0; len as usize];
        entry.read_exact(&mut packed)?;
        let job = Job {
            name,
            meta,
            size,
            crc,
            stored: entry.is_stored(),
            packed,
        };
        #[cfg(windows)]
        if stage && let Some(staging) = &mut self.staging {
            self.staged_bytes += len;
            staging.push(job);
            if self.staged_bytes >= GROUP_OUTPUT || staging.len() >= 512 {
                self.drain_staging(scope)?;
            }
            return Ok(());
        }
        self.enqueue(scope, job)
    }

    /// На Linux короткие порции перекрывают чтение и запись без ожидания сортировки.
    #[cfg(target_os = "linux")]
    pub(super) fn stream_directories(&mut self) {
        let workers = crate::zip_schedule::workers();
        self.window.fixed_depth((workers * 4).clamp(8, 32));
        self.cross_directory = true;
        self.group_entries = 16;
    }

    /// Короткие записи в единственном каталоге конкурируют за индекс NTFS.
    /// Два писателя перекрывают задержки без изменения глобального пула Rayon.
    #[cfg(windows)]
    pub(super) fn limit_flat_writes(&mut self) {
        self.window.fixed_depth(2);
    }

    /// Для смешанных ZIP две группы поочерёдно декодируют и записывают
    /// данные без пересылки коротких Store во второй пул писателей.
    #[cfg(windows)]
    pub(super) fn share_writers(&mut self) {
        self.window.fixed_depth(2);
        self.group_entries = MIXED_GROUP;
    }

    /// Включает группировку после проверки каталога ZIP. Чтение остаётся последовательным.
    #[cfg(windows)]
    pub(super) fn group_directories(&mut self) {
        self.staging = Some(Vec::new());
        self.window.spread_directories();
    }

    /// Сортируем только проверенные заголовки в пределах одной порции.
    /// Ограничение по количеству защищает от ZIP с множеством пустых записей.
    #[cfg(windows)]
    fn drain_staging(&mut self, scope: &rayon::ScopeFifo<'_>) -> Result<()> {
        let Some(mut jobs) = self.staging.take() else {
            return Ok(());
        };
        fn parent(job: &Job) -> &str {
            job.name.rsplit_once('/').map_or("", |(dir, _)| dir)
        }
        jobs.sort_by(|a, b| parent(a).cmp(parent(b)));
        for job in jobs.drain(..) {
            self.prepare(scope, &job.name, job.size, job.packed.len() as u64)?;
            self.enqueue(scope, job)?;
        }
        self.staging = Some(jobs);
        self.staged_bytes = 0;
        Ok(())
    }

    fn prepare(
        &mut self,
        scope: &rayon::ScopeFifo<'_>,
        name: &str,
        size: u64,
        len: u64,
    ) -> Result<()> {
        // Предел учитывает ожидающие задачи и текущую, ещё не переданную группу.
        // Ограничиваем группу по распакованному
        // объёму и по каталогу. Это сокращает конкуренцию за один каталог NTFS.
        let parent = Path::new(name).parent();
        let switched = self.group.last().is_some_and(|job| {
            Path::new(&job.name).parent().map(Path::as_os_str) != parent.map(Path::as_os_str)
        });
        if (switched && !self.cross_directory)
            || self.expanded + size > GROUP_OUTPUT
            || self.group_bytes + len > self.group_limit
            || size > self.single_entry
        {
            self.submit(scope)?;
        }
        while !self.jobs.is_empty() && self.bytes + self.group_bytes + len > self.budget {
            self.wait_next()?;
        }
        Ok(())
    }

    fn enqueue(&mut self, scope: &rayon::ScopeFifo<'_>, job: Job) -> Result<()> {
        let size = job.size;
        let len = job.packed.len() as u64;
        self.group.push(job);
        self.group_bytes += len;
        self.expanded += size;
        // Для тяжёлых групп сохраняем прежний параллелизм декодирования.
        // Четыре обычных файла уже покрывают издержки запуска.
        // Для совсем мелких записей накапливаем до шестнадцати имён.
        let full = self.group.len() >= self.group_entries
            || (self.cross_directory && self.group.len() >= 4 && self.expanded >= 16 << 10)
            || (self.group_entries == 64 && self.group.len() >= 16 && self.expanded >= 512 << 10);
        if full || size > self.single_entry {
            self.submit(scope)?;
        }
        Ok(())
    }

    fn submit(&mut self, scope: &rayon::ScopeFifo<'_>) -> Result<()> {
        if self.group.is_empty() {
            return Ok(());
        }
        while self.jobs.len() >= self.window.limit {
            self.wait_next()?;
        }
        let group = std::mem::take(&mut self.group);
        let len = std::mem::take(&mut self.group_bytes);
        let expanded = std::mem::take(&mut self.expanded);
        let count = group.len();
        let buffered = expanded <= GROUP_OUTPUT
            || (cfg!(feature = "native-deflate")
                && count == 1
                && expanded <= LARGE_OUTPUT
                && self.jobs.iter().all(|job| job.expanded <= GROUP_OUTPUT));
        let root = self.root.clone();
        #[cfg(windows)]
        let wide = self.window.wide;
        #[cfg(windows)]
        let shared = if !self.cross_directory && self.group_entries == 64 {
            // Смена папки всегда завершает группу. Полное имя вновь
            // проверяется перед NtCreateFile, даже при попадании в кэш.
            let path = Path::new(&group[0].name).parent().unwrap_or(Path::new(""));
            if self
                .parent
                .as_ref()
                .is_none_or(|(p, _)| p.as_os_str() != path.as_os_str())
            {
                self.parent = Some((path.to_owned(), Default::default()));
            }
            self.parent.as_ref().map(|(_, handle)| handle.clone())
        } else {
            None
        };
        #[cfg(windows)]
        let use_port = self.iocp && count >= 4;
        let (tx, rx) = mpsc::channel();
        scope.spawn_fifo(move |_| {
            #[cfg(windows)]
            let _priority = wide.then(crate::zip_schedule::WritePriority::enter);
            let mut sink = Sink::new(Some(&root), false);
            #[cfg(windows)]
            {
                sink.directory.shared = shared;
            }
            let mut buffer = Vec::new();
            #[cfg(unix)]
            sink.synchronous();
            #[cfg(windows)]
            let mut writes = if use_port { Writes::new().ok() } else { None };
            let result = group
                .chunk_by(|a, b| buffered && a.same_deflate(b))
                .try_for_each(|run| {
                    run[0].run(
                        &run[1..],
                        &mut sink,
                        &mut buffer,
                        buffered,
                        #[cfg(windows)]
                        writes.as_mut(),
                    )
                });
            #[cfg(windows)]
            let result = result.and_then(|_| {
                if let Some(port) = writes.as_mut() {
                    port.finish()?;
                }
                Ok(())
            });
            let result = result.and_then(|_| sink.finish());
            #[cfg(windows)]
            drop(writes);
            // При откате очередь может закрыться до окончания работы.
            let _ = tx.send(result);
        });
        self.jobs.push_back(Pending {
            packed: len,
            count,
            expanded,
            result: rx,
        });
        self.bytes += len;
        Ok(())
    }

    fn wait_next(&mut self) -> Result<()> {
        // Записи независимы, а ссылки и метаданные каталогов применяются
        // только после flush. При заполнении очереди освобождаем место
        // за счёт любой завершённой группы, не меняя порядок обхода ZIP.
        for (index, job) in self.jobs.iter().enumerate() {
            match job.result.try_recv() {
                Ok(done) => {
                    done?;
                    let finished = self.jobs.remove(index).expect("pending ZIP group");
                    self.complete(finished);
                    return Ok(());
                }
                Err(std::sync::mpsc::TryRecvError::Empty) => continue,
                Err(error) => return Err(error.into()),
            }
        }
        if let Some(job) = self.jobs.pop_front() {
            job.result.recv()??;
            self.complete(job);
        }
        Ok(())
    }
    fn complete(&mut self, job: Pending) {
        self.bytes -= job.packed;
        self.window
            .completed(job.count, job.expanded, self.jobs.len());
    }

    /// Все работники завершаются до установки ссылок или отката операции.
    pub(super) fn flush(&mut self, scope: &rayon::ScopeFifo<'_>) -> Result<()> {
        #[cfg(windows)]
        self.drain_staging(scope)?;
        self.submit(scope)?;
        while !self.jobs.is_empty() {
            self.wait_next()?
        }
        Ok(())
    }
}
