//! Ограниченная очередь записи небольших файлов на Unix.
//! Распаковщик уже проверил имена. Поток записи завершается до создания
//! ссылок, публикации каталога и удаления временных файлов при ошибке.
use crate::member_meta::MemberMeta;
use anyhow::{Context, Result};
use std::{
    fs::{self, File},
    io::{self, Write},
    path::{Path, PathBuf},
    sync::mpsc::{Receiver, SyncSender, sync_channel},
    thread,
};
const DEPTH: usize = 12;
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
    let mut last = PathBuf::new();
    for job in rx.into_iter().flatten() {
        let parent = job.path.parent().ok_or(io::ErrorKind::InvalidInput)?;
        if last != parent {
            fs::create_dir_all(parent)?;
            last = parent.to_owned();
        }
        let mut f = File::create_new(job.path)?;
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
    ) -> Result<()> {
        if self.worker.is_none() {
            let (tx, rx) = sync_channel(2);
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
        if self.pending.len() < DEPTH {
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
