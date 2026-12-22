//! Группирует короткие файлы для параллельного Deflate. Одна группа
//! ограничена и по байтам, и по числу записей, включая пустые файлы.
//! Единственный писатель ZIP получает результаты в порядке обхода дерева.
use crate::member_meta::MemberMeta;
use anyhow::{Result, ensure};
use rayon::prelude::*;
use std::{
    collections::VecDeque,
    fs::Metadata,
    io::{Read, Seek, Write},
    path::{Path, PathBuf},
    sync::mpsc::{self, Receiver},
};
use zip::{
    ZipWriter,
    write::{Prepared, SimpleFileOptions},
};

pub(crate) const MAX_FILE: u64 = Prepared::MAX_BYTES as u64;
const MAX_BYTES: u64 = 8 << 20;
const SMALL_FILE: u64 = 512 << 10;
const SMALL_QUEUE: u64 = 96 << 20;
// Для смешанного дерева длинные задания иначе блокируют подачу
// следующих групп на свободные ядра. Память выделяется по мере чтения.
const MIXED_QUEUE: u64 = 320 << 20;
const MIXED_ENTRIES: usize = 8192;

/// Запас под целую последнюю запись исключает ожидание пустой очереди.
fn memory_budget(cpus: usize) -> u64 {
    if cfg!(windows) && cpus >= 6 {
        return MIXED_QUEUE;
    }
    (cpus as u64 * (5 << 20)).clamp(MAX_FILE + 3 * MAX_BYTES, SMALL_QUEUE - MAX_BYTES)
}

struct Input {
    path: PathBuf,
    name: String,
    meta: Metadata,
}

impl Input {
    fn prepare(self, opts: SimpleFileOptions<'_>, scratch: &mut Vec<u8>) -> Result<Prepared> {
        crate::control::checkpoint()?;
        let opts = MemberMeta::local(&self.meta).zip_options(opts);
        if self.meta.is_dir() {
            return Ok(Prepared::directory(&self.name, opts)?);
        }
        let mut file = std::fs::File::open(&self.path)?;
        // Буфер короткой записи обслуживает соседей той же задачи Rayon.
        // Большой файл не должен удерживать память до конца группы.
        let mut single = Vec::new();
        let size = self.meta.len() as usize;
        if size > 8 << 20 && rayon::current_num_threads() <= 4 {
            let ready = Prepared::bounded_file(&self.name, opts, &mut file, size)?;
            self.check_file(&file)?;
            return Ok(ready);
        }
        let data = if size <= 128 << 10 {
            scratch
        } else {
            &mut single
        };
        if size > data.capacity() {
            data.reserve_exact(size - data.len());
        }
        if size > SMALL_FILE as usize {
            // Читаем сразу в свободную ёмкость без обнуления мегабайтного
            // буфера. Ограничитель не даёт растущему файлу превысить бюджет.
            let read = (&mut file).take(size as u64).read_to_end(data)?;
            ensure!(read == size, "input changed");
        } else {
            data.resize(size, 0);
            file.read_exact(data)?;
        }
        self.check_file(&file)?;
        drop(file);
        Ok(Prepared::file_reusing(&self.name, opts, data)?)
    }

    fn check_file(&self, file: &std::fs::File) -> Result<()> {
        let end = file.metadata()?;
        ensure!(
            end.len() == self.meta.len() && end.modified()? == self.meta.modified()?,
            "input changed"
        );
        Ok(())
    }
}

type Group = Receiver<Result<Vec<Prepared>>>;

pub(crate) struct Batch<'a, 'scope> {
    scope: &'a rayon::ScopeFifo<'scope>,
    pending: VecDeque<(u64, bool, Group)>,
    in_flight: u64,
    budget: u64,
    items_limit: usize,
    max_groups: usize,
    large: bool,
    large_pending: usize,
    items: Vec<Input>,
    bytes: u64,
}

impl<'a, 'scope> Batch<'a, 'scope> {
    pub(crate) fn new(scope: &'a rayon::ScopeFifo<'scope>) -> Self {
        let cpus = crate::zip_schedule::workers();
        let (items_limit, max_groups) = crate::zip_schedule::pack_limits(cpus);
        Self {
            scope,
            pending: VecDeque::new(),
            in_flight: 0,
            budget: memory_budget(cpus),
            items_limit,
            max_groups,
            large: false,
            large_pending: 0,
            items: Vec::new(),
            bytes: 0,
        }
    }
    /// Возвращает false для записи, которую следует обработать потоково.
    pub(crate) fn accept(&mut self, path: &Path, name: &str, meta: &Metadata) -> bool {
        if meta.is_symlink() || meta.len() > MAX_FILE {
            return false;
        }
        self.items.push(Input {
            path: path.to_owned(),
            name: name.to_owned(),
            meta: meta.clone(),
        });
        self.large |= meta.len() > SMALL_FILE;
        self.bytes += meta.len();
        true
    }

    pub(crate) fn full(&self) -> bool {
        // Длинная запись не должна задерживать выдачу остальных работникам.
        // Бюджет очереди по-прежнему учитывает её полный исходный размер.
        self.bytes >= MAX_BYTES
            || self.items.len() >= self.items_limit
            || self
                .items
                .last()
                .is_some_and(|item| item.meta.len() > SMALL_FILE)
    }

    fn write_next<W: Write + Seek>(&mut self, z: &mut ZipWriter<W>) -> Result<()> {
        let Some((bytes, large, group)) = self.pending.pop_front() else {
            return Ok(());
        };
        self.large_pending -= usize::from(large);
        self.in_flight -= bytes;
        let ready = group.recv()??;
        crate::control::checkpoint()?;
        z.append_prepared(ready)?;
        Ok(())
    }

    /// Перекрывает обход дерева, чтение и запись. Ограничения учитывают
    /// все ожидающие группы, в том числе уже сжатые вне порядка обхода.
    pub(crate) fn submit<W: Write + Seek>(
        &mut self,
        z: &mut ZipWriter<W>,
        opts: SimpleFileOptions<'scope>,
    ) -> Result<()> {
        if self.items.is_empty() {
            return Ok(());
        }
        // У коротких файлов заполняем очередь небольшими порциями.
        // Частые барьеры между ними оставляли работников без данных.
        let (limit, groups) = if self.large || self.large_pending > 0 {
            (
                self.budget,
                if self.budget > SMALL_QUEUE {
                    MIXED_ENTRIES / self.items_limit
                } else {
                    self.max_groups
                },
            )
        } else {
            (SMALL_QUEUE, self.max_groups)
        };
        while self.pending.len() >= groups || self.in_flight + self.bytes > limit {
            self.write_next(z)?;
        }
        // Не держим уже готовые буферы до исчерпания бюджета. Забираем
        // только непрерывный префикс, чтобы сохранить порядок записей ZIP.
        while (self.large || self.large_pending > 0)
            && self.pending.len() > 2
            && let Some((_, _, group)) = self.pending.front()
        {
            let ready = match group.try_recv() {
                Ok(result) => result?,
                Err(mpsc::TryRecvError::Empty) => break,
                Err(mpsc::TryRecvError::Disconnected) => anyhow::bail!("ZIP worker disconnected"),
            };
            let (bytes, large, _) = self.pending.pop_front().unwrap();
            self.large_pending -= usize::from(large);
            self.in_flight -= bytes;
            crate::control::checkpoint()?;
            z.append_prepared(ready)?;
        }
        let large = std::mem::take(&mut self.large);
        let items = std::mem::take(&mut self.items);
        let bytes = std::mem::take(&mut self.bytes);
        // Вложенный вызов на работнике Rayon не должен ждать свой пул.
        if rayon::current_thread_index().is_some()
            || (items.len() < 4 && bytes < 65536 && self.pending.is_empty())
        {
            let ready = prepare(items, opts)?;
            z.append_prepared(ready)?;
            return Ok(());
        }
        let (tx, rx) = mpsc::channel();
        self.scope.spawn_fifo(move |_| {
            // Получатель закрывается при ошибке обхода или предыдущей группы.
            let _ = tx.send(prepare(items, opts));
        });
        self.large_pending += usize::from(large);
        self.pending.push_back((bytes, large, rx));
        self.in_flight += bytes;
        Ok(())
    }

    /// Завершает все группы перед переходом к потоковой записи или каталогу ZIP.
    pub(crate) fn flush<W: Write + Seek>(
        &mut self,
        z: &mut ZipWriter<W>,
        opts: SimpleFileOptions<'scope>,
    ) -> Result<()> {
        self.submit(z, opts)?;
        while !self.pending.is_empty() {
            self.write_next(z)?
        }
        Ok(())
    }
}

fn prepare(items: Vec<Input>, opts: SimpleFileOptions<'_>) -> Result<Vec<Prepared>> {
    let grain = if items.iter().all(|item| item.meta.len() <= 128 << 10) {
        // На небольшом пуле оставляем больше возможностей для балансировки.
        if rayon::current_num_threads() <= 3 {
            4
        } else {
            8
        }
    } else {
        1
    };
    items
        .into_par_iter()
        .with_min_len(grain)
        .map_init(Vec::new, |scratch, item| item.prepare(opts, scratch))
        .collect::<Vec<_>>()
        .into_iter()
        .collect()
}
