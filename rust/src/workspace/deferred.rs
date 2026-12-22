//! Журнал одиночных файлов, оставшихся на отключённом томе.
//! Локальная запись не содержит абсолютного пути. Повторная уборка
//! ограничена тем же каталогом назначения и точными идентификаторами.
use sha2::{Digest, Sha256};
use std::{
    fs::{self, File},
    io,
    path::{Path, PathBuf},
};

#[cfg(unix)]
#[path = "deferred_unix.rs"]
mod volume;
#[cfg(windows)]
#[path = "deferred_windows.rs"]
mod volume;

const PREFIX: &str = ".zyl-work-";
const RANDOM: usize = 20;

fn registry(parent: &Path) -> io::Result<PathBuf> {
    let home = if cfg!(windows) {
        "LOCALAPPDATA"
    } else {
        "HOME"
    };
    let root = PathBuf::from(std::env::var_os(home).ok_or(io::ErrorKind::NotFound)?);
    if !root.is_absolute() {
        return Err(io::ErrorKind::InvalidInput.into());
    }
    let key = Sha256::digest(parent.canonicalize()?.as_os_str().as_encoded_bytes());
    let cache = root.join(".zyl-cleanup-v1");
    let base = cache.join(format!("{key:x}"));
    for path in [&cache, &base] {
        match path.symlink_metadata() {
            Ok(meta) if !meta.is_dir() => return Err(io::ErrorKind::InvalidData.into()),
            Err(error) if error.kind() != io::ErrorKind::NotFound => return Err(error),
            _ => {}
        }
    }
    Ok(base)
}

fn valid(value: &str) -> bool {
    value.len() == RANDOM && value.bytes().all(|c| c.is_ascii_alphanumeric())
}

/// Блокировка живёт до завершения помощника. После аварии её снимает ОС.
pub(super) struct Ticket {
    path: PathBuf,
    lock: File,
}

impl Ticket {
    pub(super) fn record(dir: &Path, temp: &tempfile::NamedTempFile) -> io::Result<Self> {
        let token = dir
            .file_name()
            .and_then(|s| s.to_str())
            .and_then(|s| s.strip_prefix(PREFIX))
            .filter(|s| valid(s))
            .ok_or(io::ErrorKind::InvalidInput)?;
        let file = temp
            .path()
            .file_name()
            .and_then(|s| s.to_str())
            .ok_or(io::ErrorKind::InvalidInput)?;
        let id = volume::identity(dir, temp.as_file())?;
        let base = registry(dir.parent().ok_or(io::ErrorKind::InvalidInput)?)?;
        let mut options = fs::DirBuilder::new();
        #[cfg(unix)]
        {
            use std::os::unix::fs::DirBuilderExt;
            options.mode(0o700);
        }
        options.recursive(true).create(&base)?;
        let path = base.join(format!("{token}-{file}-{id}"));
        let lock = match File::create_new(&path) {
            Err(error) if error.kind() == io::ErrorKind::NotFound => {
                // Завершившийся сосед мог удалить пустой каталог журнала.
                options.recursive(true).create(&base)?;
                File::create_new(&path)?
            }
            result => result?,
        };
        lock.try_lock()?;
        // Пока запись не подготовлена, другой процесс не может её принять.
        lock.set_len(1)?;
        Ok(Self { path, lock })
    }

    pub(super) fn finish(self) {
        drop(self.lock);
        forget(&self.path);
    }
}

fn forget(path: &Path) {
    if fs::remove_file(path).is_ok() {
        // Параллельные операции могут оставить каталог непустым.
        if let Some(dir) = path.parent() {
            let _ = fs::remove_dir(dir);
        }
    }
}

fn retry(parent: &Path, entry: fs::DirEntry) -> io::Result<()> {
    let name = entry.file_name();
    let Some(name) = name.to_str() else {
        return Ok(());
    };
    let mut fields = name.splitn(3, '-');
    let (Some(token), Some(file), Some(id)) = (fields.next(), fields.next(), fields.next()) else {
        return Ok(());
    };
    let suffix = file.strip_suffix(".cab").unwrap_or(file);
    if !valid(token)
        || !suffix.strip_prefix(".tmp").is_some_and(valid)
        || id.len() != 64
        || !id.bytes().all(|b| b.is_ascii_hexdigit())
        || !entry.file_type()?.is_file()
    {
        return Ok(());
    }
    let lock = File::options().read(true).write(true).open(entry.path())?;
    if lock.try_lock().is_err() || lock.metadata()?.len() != 1 {
        return Ok(());
    }
    let dir = parent.join(format!("{PREFIX}{token}"));
    match volume::remove(&dir, file, id) {
        Ok(()) => {
            // Чужие файлы, подкаталоги и ссылки не трогаем.
            let _ = fs::remove_dir(&dir);
        }
        Err(err) if err.kind() == io::ErrorKind::NotFound => {}
        Err(err) => return Err(err),
    }
    drop(lock);
    forget(&entry.path());
    Ok(())
}

/// Недоступный журнал не должен блокировать новую операцию.
pub(super) fn sweep(parent: &Path) {
    let Ok(base) = registry(parent) else { return };
    let Ok(entries) = fs::read_dir(base) else {
        return;
    };
    for entry in entries {
        if let Err(error) = entry.and_then(|entry| retry(parent, entry)) {
            eprintln!("deferred workspace cleanup: {error}");
        }
    }
}
