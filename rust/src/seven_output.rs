//! Публикация 7z на macOS и Windows. На Mac подготовка каталога идёт
//! параллельно с кодированием. На Windows короткие операции передаются
//! модулю seven_ntfs, а большие деревья извлекаются под защитой Workspace.
#[cfg(target_os = "macos")]
use crate::workspace::Workspace;
#[cfg(windows)]
use std::io;
use std::io::Read;
#[cfg(target_os = "macos")]
use std::io::{self, Seek, SeekFrom, Write};
use std::path::Path;
#[cfg(target_os = "macos")]
use std::thread::ScopedJoinHandle;
#[cfg(target_os = "macos")]
use tempfile::NamedTempFile;

#[cfg(target_os = "macos")]
type Output = (NamedTempFile, Workspace);

#[cfg(target_os = "macos")]
struct Pending<'a> {
    job: Option<ScopedJoinHandle<'a, anyhow::Result<Output>>>,
    ready: Option<Output>,
    prefix: Vec<u8>,
}

#[cfg(target_os = "macos")]
impl Pending<'_> {
    fn file(&mut self) -> io::Result<&mut NamedTempFile> {
        if let Some(job) = self.job.take() {
            let (mut file, workspace) = job
                .join()
                .map_err(|_| io::Error::other("7z workspace thread failed"))?
                .map_err(io::Error::other)?;
            file.write_all(&self.prefix)?;
            self.ready = Some((file, workspace));
        }
        Ok(&mut self.ready.as_mut().ok_or(io::ErrorKind::BrokenPipe)?.0)
    }
}
#[cfg(target_os = "macos")]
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
#[cfg(target_os = "macos")]
impl Seek for Pending<'_> {
    fn seek(&mut self, pos: SeekFrom) -> io::Result<u64> {
        if self.job.is_some() && pos == SeekFrom::Current(0) {
            return Ok(self.prefix.len() as u64);
        }
        self.file()?.seek(pos)
    }
}

/// Формирует 7z и публикует результат только после записи заголовка и sync_all.
/// Все ошибки фоновой подготовки возвращаются до публикации.
pub(crate) fn pack(
    base: &Path,
    source: &Path,
    dest: &Path,
    level: u32,
    password: Option<&[u8]>,
    profile: crate::SevenProfile,
) -> anyhow::Result<()> {
    #[cfg(windows)]
    {
        let mut out = crate::seven_ntfs::Output::new(base);
        crate::containers::pack_seven(source, &mut out, level, password, profile)?;
        out.publish(dest)
    }
    #[cfg(target_os = "macos")]
    std::thread::scope(|scope| {
        let job = std::thread::Builder::new()
            .name("7z-workspace".into())
            .spawn_scoped(scope, || {
                let workspace = Workspace::start(base)?;
                Ok((workspace.temporary("")?, workspace))
            })?;
        let mut out = Pending {
            job: Some(job),
            ready: None,
            prefix: Vec::new(),
        };
        crate::containers::pack_seven(source, &mut out, level, password, profile)?;
        crate::control::checkpoint()?;
        out.file()?.as_file().sync_all()?;
        let (file, _workspace) = out
            .ready
            .ok_or(io::Error::from(io::ErrorKind::BrokenPipe))?;
        file.persist_noclobber(dest)?;
        Ok(())
    })
}

/// Перекрывает подготовку рабочего дерева с декодированием первых записей.
/// Одиночный файл на NTFS фиксируется вместе с каталогом после проверки CRC.
pub(crate) fn extract(
    source: &Path,
    dir: &Path,
    password: Option<&[u8]>,
    list: bool,
    smart: bool,
    wrap: bool,
) -> anyhow::Result<()> {
    use crate::containers::{Sink, seven_entry};
    use seven::{ArchiveReader, Password};
    let parent = crate::parent(dir)?;
    let open = || -> anyhow::Result<_> {
        let pw = match password {
            Some(p) => Password::new(std::str::from_utf8(p)?),
            None => Password::empty(),
        };
        let archive = ArchiveReader::new(std::fs::File::open(source)?, pw)?;
        Ok(archive)
    };
    #[cfg(windows)]
    let mut archive = open()?;
    #[cfg(windows)]
    if !list && crate::seven_ntfs::extract_one(&mut archive, dir)? {
        if smart {
            println!("OUTPUT {}", dir.display());
        }
        return Ok(());
    }
    #[cfg(windows)]
    if crate::seven_small::eligible(&archive.archive().files) {
        return crate::seven_small::extract(&mut archive, dir, list, smart, wrap);
    }
    const MAX_PREFIX_ENTRIES: usize = 64;
    #[cfg(windows)]
    const MAX_BUFFERED: usize = 2 << 20;
    const MAX_COMPACT_BYTES: u64 = 4 << 20;
    std::thread::scope(|scope| {
        let mut job = Some(
            std::thread::Builder::new()
                .name("7z-workspace".into())
                .spawn_scoped(scope, || -> anyhow::Result<_> {
                    #[cfg(windows)]
                    let workspace = crate::workspace::windows::start(parent)?;
                    #[cfg(target_os = "macos")]
                    let workspace = Workspace::start(parent)?;
                    Ok((tempfile::tempdir_in(workspace.path())?, workspace))
                })?,
        );
        let stage = std::cell::OnceCell::new();
        let mut prepare = |wait: bool| -> io::Result<()> {
            if !wait && job.as_ref().is_some_and(|handle| !handle.is_finished()) {
                return Ok(());
            }
            if let Some(thread) = job.take() {
                let ready = thread
                    .join()
                    .map_err(|_| io::Error::other("7z workspace thread failed"))?
                    .map_err(io::Error::other)?;
                stage
                    .set(ready)
                    .map_err(|_| io::Error::other("duplicate workspace"))?;
            }
            Ok(())
        };
        #[cfg(target_os = "macos")]
        let mut archive = open()?;
        let entries = archive.archive().files.len();
        let compact = entries <= 128
            && archive
                .archive()
                .files
                .iter()
                .fold(0u64, |n, e| n.saturating_add(e.size()))
                <= MAX_COMPACT_BYTES;
        let mut output = None;
        let mut pending = Vec::new();

        #[cfg(windows)]
        let mut capacity = MAX_BUFFERED;
        let open_sink =
            |pending: &mut Vec<(seven::ArchiveEntry, Vec<u8>)>| -> io::Result<Sink<'_>> {
                let path = stage.get().ok_or(io::ErrorKind::BrokenPipe)?.0.path();
                let mut sink = Sink::new(Some(path), list);
                sink.seven_pipeline(entries, compact);
                for (entry, data) in pending.drain(..) {
                    seven_entry(&mut sink, &entry, &mut data.as_slice())?;
                }
                Ok(sink)
            };
        archive.for_each_entries(|e, r| {
            if let Some(sink) = &mut output {
                return seven_entry(sink, e, r);
            }
            // Каталог 7z часто начинается с пустых папок. Они не должны
            // останавливать декодирование первого блока до запуска помощника.
            if !e.has_stream && pending.len() < MAX_PREFIX_ENTRIES && e.name().len() <= 4096 {
                pending.push((e.clone(), Vec::new()));
                return Ok(true);
            }
            // Пока помощник запускается, декодируем короткие записи по порядку.
            #[cfg(windows)]
            if compact
                && pending.len() < MAX_PREFIX_ENTRIES
                && e.name().len() <= 4096
                && e.size() <= capacity as u64
            {
                crate::control::checkpoint().map_err(io::Error::other)?;
                let mut bytes = vec![0; e.size() as usize];
                // Большая запись в конце блока не должна задерживать уже
                // декодированные файлы до своего последнего байта.
                const POLL_BYTES: usize = 64 << 10;
                for chunk in bytes.chunks_mut(POLL_BYTES) {
                    r.read_exact(chunk)?;
                    if !pending.is_empty() && e.size() > POLL_BYTES as u64 {
                        prepare(false)?;
                        if stage.get().is_some() {
                            output = Some(open_sink(&mut pending)?);
                        }
                    }
                }
                if r.read(&mut [0])? != 0 {
                    return Err(io::Error::other("invalid 7z size"));
                }
                if let Some(sink) = &mut output {
                    return seven_entry(sink, e, &mut bytes.as_slice());
                }
                capacity -= bytes.len();
                pending.push((e.clone(), bytes));
                // Начинаем запись сразу после подготовки каталога, пока декодер
                // обрабатывает оставшиеся записи того же Solid-блока.
                prepare(false)?;
                if stage.get().is_some() {
                    output = Some(open_sink(&mut pending)?);
                }
                return Ok(true);
            }
            // Жёсткий предел независимо от размера, объявленного архивом.
            let mut prefix = Vec::new();
            (&mut *r).take(1 << 20).read_to_end(&mut prefix)?;
            prepare(true)?;
            let mut sink = open_sink(&mut pending)?;
            let ok = seven_entry(&mut sink, e, &mut prefix.as_slice().chain(r))?;
            output = Some(sink);
            Ok(ok)
        })?;
        match output {
            Some(sink) => sink.finish()?,
            None => {
                prepare(true)?;
                open_sink(&mut pending)?.finish()?;
            }
        }
        let path = stage
            .get()
            .ok_or(io::Error::from(io::ErrorKind::BrokenPipe))?
            .0
            .path();
        let actual = crate::publish::directory(path, dir, smart, wrap)?;
        if smart {
            println!("OUTPUT {}", actual.display());
        }
        Ok(())
    })
}
