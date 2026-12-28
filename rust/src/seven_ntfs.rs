//! Публикация коротких 7z и одиночных файлов через транзакцию NTFS.
//! До фиксации данные невидимы. При завершении процесса ОС откатывает запись.
//! Если транзакция недоступна, вызывающий код использует обычный Workspace.
use crate::workspace::Workspace;
use std::{
    fs::File,
    io::{self, Cursor, Seek, SeekFrom, Write},
    os::windows::{
        ffi::OsStrExt,
        io::{AsRawHandle, FromRawHandle, OwnedHandle},
    },
    path::Path,
    ptr::{null, null_mut},
};
use tempfile::NamedTempFile;
use windows_sys::Win32::{
    Foundation::{GENERIC_WRITE, INVALID_HANDLE_VALUE},
    Storage::FileSystem::{
        CREATE_NEW, CommitTransaction, CreateDirectoryTransactedW, CreateFileTransactedW,
        CreateTransaction, FILE_ATTRIBUTE_NORMAL,
    },
};

const LIMIT: usize = 2 << 20;

fn wide(path: &Path) -> Option<Vec<u16>> {
    let mut w: Vec<_> = path.as_os_str().encode_wide().collect();
    if w.contains(&0) {
        return None;
    }
    w.push(0);
    Some(w)
}

struct Transaction(OwnedHandle);
impl Transaction {
    // Все указатели действуют только на время синхронных вызовов Win32.
    // Владение каждым успешным дескриптором передаётся Rust ровно один раз.
    fn start() -> Option<Self> {
        let raw = unsafe { CreateTransaction(null_mut(), null_mut(), 0, 0, 0, 0, null()) };
        if raw == INVALID_HANDLE_VALUE {
            return None;
        }
        Some(Self(unsafe { OwnedHandle::from_raw_handle(raw) }))
    }
    fn directory(&self, path: &Path) -> Option<()> {
        let name = wide(path)?;
        (unsafe {
            CreateDirectoryTransactedW(null(), name.as_ptr(), null(), self.0.as_raw_handle())
        } != 0)
            .then_some(())
    }
    fn file(&self, path: &Path) -> Option<File> {
        let name = wide(path)?;
        let raw = unsafe {
            CreateFileTransactedW(
                name.as_ptr(),
                GENERIC_WRITE,
                0,
                null(),
                CREATE_NEW,
                FILE_ATTRIBUTE_NORMAL,
                null_mut(),
                self.0.as_raw_handle(),
                null(),
                null(),
            )
        };
        if raw == INVALID_HANDLE_VALUE {
            return None;
        }
        Some(unsafe { File::from_raw_handle(raw) })
    }
    fn commit(self) -> anyhow::Result<()> {
        crate::control::checkpoint()?;
        if unsafe { CommitTransaction(self.0.as_raw_handle()) } == 0 {
            return Err(io::Error::last_os_error().into());
        }
        Ok(())
    }
}

/// Ограничивает буфер готового архива. При превышении лимита переносит
/// накопленные байты в защищённый файл без повторного сжатия.
pub(super) struct Output<'a> {
    base: &'a Path,
    bytes: Cursor<Vec<u8>>,
    disk: Option<(NamedTempFile, Workspace)>,
}
impl<'a> Output<'a> {
    /// Создаёт пустой приёмник для записи в каталоге назначения.
    pub(super) fn new(base: &'a Path) -> Self {
        Self {
            base,
            bytes: Cursor::default(),
            disk: None,
        }
    }
    fn spill(&mut self) -> io::Result<()> {
        let owner = Workspace::start(self.base).map_err(io::Error::other)?;
        let mut file = owner.temporary("")?;
        file.write_all(self.bytes.get_ref())?;
        file.seek(SeekFrom::Start(self.bytes.position()))?;
        self.bytes = Cursor::default();
        self.disk = Some((file, owner));
        Ok(())
    }
    /// Синхронизирует данные и публикует только новый файл. Ошибки записи
    /// и фиксации возвращаются вызывающему коду без повторной попытки.
    pub(super) fn publish(mut self, dest: &Path) -> anyhow::Result<()> {
        crate::control::checkpoint()?;
        if self.disk.is_none() {
            if let Some(tx) = Transaction::start()
                && let Some(mut file) = tx.file(dest)
            {
                file.write_all(self.bytes.get_ref())?;
                file.sync_all()?;
                drop(file);
                return tx.commit();
            }
            self.spill()?;
        }
        let (file, _owner) = self
            .disk
            .take()
            .ok_or(io::Error::from(io::ErrorKind::BrokenPipe))?;
        file.as_file().sync_all()?;
        crate::control::checkpoint()?;
        file.persist_noclobber(dest)?;
        Ok(())
    }
}
impl Write for Output<'_> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        if self.disk.is_none()
            && self.bytes.position().saturating_add(b.len() as u64) > LIMIT as u64
        {
            self.spill()?;
        }
        match &mut self.disk {
            Some((file, _)) => file.write(b),
            None => self.bytes.write(b),
        }
    }
    fn flush(&mut self) -> io::Result<()> {
        if let Some((file, _)) = &mut self.disk {
            file.flush()?;
        }
        Ok(())
    }
}
impl Seek for Output<'_> {
    fn seek(&mut self, pos: SeekFrom) -> io::Result<u64> {
        match &mut self.disk {
            Some((file, _)) => file.seek(pos),
            None => self.bytes.seek(pos),
        }
    }
}

/// Извлекает ровно один обычный файл в новый каталог. Возвращает false
/// до чтения потока, если требуется обычный временный каталог.
pub(super) fn extract_one(
    archive: &mut seven::ArchiveReader<File>,
    dir: &Path,
) -> anyhow::Result<bool> {
    use crate::containers::seven_entry;
    let [entry] = archive.archive().files.as_slice() else {
        return Ok(false);
    };
    if entry.is_directory()
        || entry.is_anti_item()
        || entry.size() > LIMIT as u64
        || entry.name().contains('/')
        || (entry.has_windows_attributes && entry.windows_attributes >> 28 == 0xa)
    {
        return Ok(false);
    }
    let name = entry.name().to_owned();
    publish_one(dir, &name, |sink| {
        archive.for_each_entries(|e, r| seven_entry(sink, e, r))?;
        Ok(())
    })
}

/// Записывает один обычный файл ZIP или 7z в новый каталог на NTFS.
/// При недоступности транзакции возвращает false до вызова декодера.
/// Любая ошибка проверки или записи отменяет публикацию каталога.
pub(super) fn publish_one(
    dir: &Path,
    name: &str,
    decode: impl FnOnce(&mut crate::containers::Sink<'_>) -> anyhow::Result<()>,
) -> anyhow::Result<bool> {
    use crate::containers::Sink;
    crate::validate(name)?;
    let Some(tx) = Transaction::start() else {
        return Ok(false);
    };
    if tx.directory(dir).is_none() {
        return Ok(false);
    }
    let Some(mut file) = tx.file(&dir.join(name)) else {
        return Ok(false);
    };
    let mut written = false;
    {
        let mut receive = |_: &str,
                           is_dir: bool,
                           size: u64,
                           meta: crate::member_meta::MemberMeta,
                           input: &mut dyn io::Read| {
            anyhow::ensure!(!is_dir && !written && size <= LIMIT as u64);
            if size <= 8192 {
                anyhow::ensure!(io::copy(input, &mut file)? == size);
            } else {
                crate::containers::copy_large(input, &mut file, size, &mut Vec::new())?;
            }
            meta.stamp(&file)?;
            written = true;
            Ok(())
        };
        let mut sink = Sink::forward(&mut receive);
        decode(&mut sink)?;
        sink.finish()?;
    }
    anyhow::ensure!(written);
    drop(file);
    tx.commit()?;
    Ok(true)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rollback_without_destructors() -> anyhow::Result<()> {
        const CHILD: &str = "ZYL_TEST_TX_CHILD";
        if std::env::var_os(CHILD).is_some() {
            let tx = Transaction::start().expect("transaction");
            let dest = Path::new("uncommitted");
            tx.directory(dest).expect("directory");
            let mut file = tx.file(&dest.join("data")).expect("file");
            file.write_all(b"uncommitted")?;
            file.sync_all()?;
            // Процесс завершается при открытых дескрипторах без вызова Drop.
            std::process::exit(93);
        }
        let temp = tempfile::tempdir()?;
        if !Transaction::start()
            .is_some_and(|tx| tx.directory(&temp.path().join("probe")).is_some())
        {
            eprintln!("Transactional NTFS unavailable");
            return Ok(());
        }
        let status = std::process::Command::new(std::env::current_exe()?)
            .current_dir(temp.path())
            .args(["--exact", "seven_ntfs::tests::rollback_without_destructors"])
            .env(CHILD, "1")
            .status()?;
        assert_eq!(status.code(), Some(93));
        assert_eq!(temp.path().read_dir()?.count(), 0);
        Ok(())
    }

    #[test]
    fn preserves_header_and_payload_across_spill() -> anyhow::Result<()> {
        let dir = tempfile::tempdir()?;
        let mut out = Output::new(dir.path());
        out.write_all(&vec![42; LIMIT])?;
        assert!(out.disk.is_none());
        out.write_all(&[9])?;
        assert!(out.disk.is_some());
        out.rewind()?;
        out.write_all(&[1, 2])?;
        assert_eq!(out.seek(SeekFrom::End(0))?, LIMIT as u64 + 1);
        let dest = dir.path().join("test.7z");
        out.publish(&dest)?;
        let bytes = std::fs::read(dest)?;
        assert_eq!(&bytes[..2], &[1, 2]);
        assert!(bytes[2..LIMIT].iter().all(|&b| b == 42));
        assert_eq!(&bytes[LIMIT..], &[9]);
        Ok(())
    }

    #[test]
    fn concurrent_destination_is_never_overwritten() -> anyhow::Result<()> {
        let dir = tempfile::tempdir()?;
        let dest = dir.path().join("test.7z");
        let mut out = Output::new(dir.path());
        out.write_all(b"new")?;
        std::fs::write(&dest, b"existing")?;
        assert!(out.publish(&dest).is_err());
        assert_eq!(std::fs::read(dest)?, b"existing");
        assert_eq!(dir.path().read_dir()?.count(), 1);
        Ok(())
    }
}
