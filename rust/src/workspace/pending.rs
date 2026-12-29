//! Подготовка защищённого файла архива одновременно с кодированием.
//! Первые байты заголовка остаются в памяти до готовности Workspace.
//! Любая ошибка останавливает публикацию и освобождает рабочий каталог.
use super::Workspace;
use std::{
    io::{self, Seek, SeekFrom, Write},
    path::Path,
    thread::ScopedJoinHandle,
};
use tempfile::NamedTempFile;

type Output = (NamedTempFile, Workspace);

/// Записывает короткий префикс до первого позиционирования или сброса.
pub(crate) struct Pending<'a> {
    job: Option<ScopedJoinHandle<'a, anyhow::Result<Output>>>,
    ready: Option<Output>,
    prefix: Vec<u8>,
}

impl Pending<'_> {
    fn file(&mut self) -> io::Result<&mut NamedTempFile> {
        if let Some(job) = self.job.take() {
            let (mut file, workspace) = job
                .join()
                .map_err(|_| io::Error::other("archive workspace thread failed"))?
                .map_err(io::Error::other)?;
            file.write_all(&self.prefix)?;
            self.ready = Some((file, workspace));
        }
        Ok(&mut self.ready.as_mut().ok_or(io::ErrorKind::BrokenPipe)?.0)
    }
}
impl Write for Pending<'_> {
    fn write(&mut self, bytes: &[u8]) -> io::Result<usize> {
        if self.job.is_some() && bytes.len() <= 4096 - self.prefix.len() {
            self.prefix.extend_from_slice(bytes);
            return Ok(bytes.len());
        }
        self.file()?.write(bytes)
    }
    fn flush(&mut self) -> io::Result<()> {
        self.file()?.flush()
    }
}
impl Seek for Pending<'_> {
    fn seek(&mut self, pos: SeekFrom) -> io::Result<u64> {
        if self.job.is_some() && pos == SeekFrom::Current(0) {
            return Ok(self.prefix.len() as u64);
        }
        self.file()?.seek(pos)
    }
}

/// Выполняет запись, проверяет отмену и синхронизирует новый архив.
/// Ошибки фоновой подготовки и записи возвращаются до переименования.
pub(crate) fn publish(
    base: &Path,
    dest: &Path,
    encode: impl FnOnce(&mut Pending<'_>) -> anyhow::Result<()>,
) -> anyhow::Result<()> {
    std::thread::scope(|scope| {
        let job = std::thread::Builder::new()
            .name("archive-workspace".into())
            .spawn_scoped(scope, || {
                let workspace = Workspace::start(base)?;
                Ok((workspace.temporary("")?, workspace))
            })?;
        let mut out = Pending {
            job: Some(job),
            ready: None,
            prefix: Vec::new(),
        };
        encode(&mut out)?;
        crate::control::checkpoint()?;
        out.file()?.as_file().sync_all()?;
        let (file, _workspace) = out
            .ready
            .ok_or(io::Error::from(io::ErrorKind::BrokenPipe))?;
        file.persist_noclobber(dest)?;
        Ok(())
    })
}
