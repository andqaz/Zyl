//! Ограниченная очередь записи небольших файлов.
//! Распаковщик уже проверил имена. Поток записи завершается до создания
//! ссылок, публикации каталога и удаления временных файлов при ошибке.
use crate::member_meta::MemberMeta;
use anyhow::{Context, Result};
use std::{
    io::{self, Write},
    path::{Path, PathBuf},
    sync::mpsc::{Receiver, SyncSender, sync_channel},
    thread,
};
const DEPTH: usize = if cfg!(windows) { 4 } else { 12 };
pub(crate) const GROUP: usize = if cfg!(windows) { 8 } else { 1 };
const BACKLOG: usize = 2;

/// Учитывает ограничения маски процессоров текущего процесса Windows.
#[cfg(windows)]
pub(crate) fn available_cpus() -> usize {
    use windows_sys::Win32::System::Threading::{GetCurrentProcess, GetProcessAffinityMask};
    let mut process = 0;
    let mut system = 0;
    let mut cpus = thread::available_parallelism().map_or(1, usize::from);
    // Псевдодескриптор относится к текущему процессу, обе маски живут до возврата.
    if unsafe { GetProcessAffinityMask(GetCurrentProcess(), &mut process, &mut system) } != 0
        && process != 0
    {
        cpus = cpus.min(process.count_ones() as usize);
    }
    cpus
}

/// Два писателя позволяют продолжить запись, пока один ожидает NTFS.
#[cfg(windows)]
pub(crate) fn zip_workers() -> usize {
    writer_count(crate::zip_schedule::workers())
}

#[cfg(windows)]
fn writer_count(count: usize) -> usize {
    match count {
        1 => 1,
        n => n.saturating_sub(1).clamp(2, 4),
    }
}

/// Для Solid вычисляем предел без инициализации глобального пула.
#[cfg(windows)]
pub(crate) fn seven_workers() -> usize {
    writer_count(available_cpus().min(seven_limit()))
}

/// На двух CPU оставляем один поток декодеру и один писателю компактного
/// архива. Для больших деревьев сохраняем группировку и два писателя.
#[cfg(windows)]
pub(crate) fn seven_writers(compact: bool, entries: usize) -> usize {
    let cpus = available_cpus().min(seven_limit());
    if compact {
        cpus.saturating_sub(1).clamp(1, 4).min(entries)
    } else {
        writer_count(cpus).min(2)
    }
}

#[cfg(windows)]
fn seven_limit() -> usize {
    // У писателей собственные потоки. Запрос размера глобального пула Rayon
    // запускает его даже при последовательном чтении Solid.
    std::env::var("RAYON_NUM_THREADS")
        .ok()
        .and_then(|s| s.parse::<usize>().ok())
        .filter(|&n| n > 0)
        .unwrap_or(usize::MAX)
}

struct Job {
    path: PathBuf,
    data: Vec<u8>,
    meta: MemberMeta,
}
#[derive(Default)]
pub(crate) struct Queue {
    worker: Option<thread::JoinHandle<io::Result<()>>>,
    send: Option<SyncSender<Vec<Job>>>,
    pending: Vec<Job>,
    recycled: Option<Receiver<Vec<u8>>>,
}
fn write_jobs(rx: Receiver<Vec<Job>>, back: SyncSender<Vec<u8>>) -> io::Result<()> {
    #[cfg(unix)]
    let mut last = PathBuf::new();
    #[cfg(windows)]
    let mut directory = crate::output::platform::Directory::default();
    for job in rx.into_iter().flatten() {
        #[cfg(unix)]
        {
            let parent = job.path.parent().ok_or(io::ErrorKind::InvalidInput)?;
            if last != parent {
                std::fs::create_dir_all(parent)?;
                last = parent.to_owned();
            }
        }
        #[cfg(windows)]
        let mut f = directory.create_sized(&job.path, job.data.len() as u64)?;
        #[cfg(unix)]
        let mut f = std::fs::File::create_new(job.path)?;
        f.write_all(&job.data)?;
        job.meta.stamp(&f)?;
        // Невостребованный буфер освобождается, завершение никогда не блокируется.
        let _ = back.try_send(job.data);
    }
    Ok(())
}
impl Queue {
    /// Передаёт готовую запись и возвращает свободный буфер декодеру.
    pub(crate) fn push(
        &mut self,
        root: &Path,
        name: &str,
        data: &mut Vec<u8>,
        meta: MemberMeta,
        immediate: bool,
    ) -> Result<()> {
        if self.worker.is_none() {
            // Для коротких 7z общий объём уже ограничен 4 МиБ. Разрешаем
            // декодеру продолжить работу при задержке создания отдельных файлов.
            let slots = if immediate { DEPTH * BACKLOG } else { BACKLOG };
            let (tx, rx) = sync_channel(slots);
            let (back, buffers) = sync_channel(DEPTH * 3);
            self.worker = Some(
                thread::Builder::new()
                    .name("archive-output".into())
                    .spawn(move || write_jobs(rx, back))?,
            );
            self.send = Some(tx);
            self.recycled = Some(buffers);
        }
        let spare = self
            .recycled
            .as_ref()
            .and_then(|r| r.try_recv().ok())
            .unwrap_or_default();
        let job = Job {
            path: root.join(name),
            data: std::mem::replace(data, spare),
            meta,
        };
        self.pending.push(job);
        if !immediate && self.pending.len() < DEPTH {
            return Ok(());
        }
        if self
            .send
            .as_ref()
            .context("missing output queue")?
            .send(std::mem::take(&mut self.pending))
            .is_err()
        {
            self.finish()?;
            anyhow::bail!("output queue closed")
        }
        Ok(())
    }
    /// Закрывает очередь и возвращает исходную ошибку записи, если она была.
    pub(crate) fn finish(&mut self) -> Result<()> {
        let mut disconnected = false;
        if let Some(tx) = self.send.take()
            && !self.pending.is_empty()
        {
            disconnected = tx.send(std::mem::take(&mut self.pending)).is_err();
        }
        if let Some(worker) = self.worker.take() {
            worker
                .join()
                .map_err(|_| anyhow::anyhow!("archive writer failed"))??;
        }
        anyhow::ensure!(!disconnected, "output queue closed");
        Ok(())
    }
}
impl Drop for Queue {
    fn drop(&mut self) {
        self.pending.clear();
        // При ошибке декодирования основная ошибка уже передаётся вызывающему коду.
        if let Err(error) = self.finish() {
            eprintln!("archive writer: {error}")
        }
    }
}
