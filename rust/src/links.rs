//! Расширенные записи ZYL. Обход никогда не читает содержимое через ссылку.
//! Ссылки создаются после проверки архива и окончания записи обычных файлов.
use anyhow::{Context, Result, ensure};
use std::{
    collections::{HashMap, HashSet},
    fs::{self, File, Metadata},
    io::Write,
    path::Path,
};

#[cfg(unix)]
fn identity(_f: &File, m: &Metadata) -> Result<Option<(u64, u64)>> {
    use std::os::unix::fs::MetadataExt;
    Ok((m.nlink() > 1).then(|| (m.dev(), m.ino())))
}
#[cfg(windows)]
pub(crate) fn identity(f: &File, m: &Metadata) -> Result<Option<(u64, u64)>> {
    use std::os::windows::io::AsRawHandle;
    use windows_sys::Win32::Storage::FileSystem::{
        BY_HANDLE_FILE_INFORMATION, GetFileInformationByHandle,
    };
    let mut info = BY_HANDLE_FILE_INFORMATION::default();
    // Дескриптор открыт на время вызова, структура принимает выходные поля API.
    if unsafe { GetFileInformationByHandle(f.as_raw_handle(), &mut info) } == 0 {
        return Err(std::io::Error::last_os_error().into());
    }
    use std::os::windows::fs::MetadataExt;
    use windows_sys::Win32::Storage::FileSystem::{
        FILE_ATTRIBUTE_DIRECTORY, FILE_ATTRIBUTE_REPARSE_POINT, FILE_ATTRIBUTE_SPARSE_FILE,
    };
    // Один запрос к NTFS для проверки размера, времени записи, типа и числа связей.
    let modified = info.ftLastWriteTime;
    let size = (u64::from(info.nFileSizeHigh) << 32) | u64::from(info.nFileSizeLow);
    let stamp = (u64::from(modified.dwHighDateTime) << 32) | u64::from(modified.dwLowDateTime);
    ensure!(
        info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT) == 0
            && (info.dwFileAttributes ^ m.file_attributes()) & FILE_ATTRIBUTE_SPARSE_FILE == 0
            && size == m.len()
            && stamp == m.last_write_time(),
        "input changed"
    );
    Ok((info.nNumberOfLinks > 1).then_some((
        info.dwVolumeSerialNumber.into(),
        (u64::from(info.nFileIndexHigh) << 32) | u64::from(info.nFileIndexLow),
    )))
}

#[derive(Default)]
pub(crate) struct Sources(HashMap<(u64, u64), String>);
impl Sources {
    pub(crate) fn classify(
        &mut self,
        f: &File,
        m: &Metadata,
        name: &str,
    ) -> Result<(u8, Option<&str>)> {
        Ok(self.register(identity(f, m)?, name))
    }
    pub(crate) fn register(&mut self, id: Option<(u64, u64)>, name: &str) -> (u8, Option<&str>) {
        use std::collections::hash_map::Entry;
        let Some(id) = id else {
            return (1, None);
        };
        match self.0.entry(id) {
            Entry::Vacant(first) => {
                first.insert(name.to_owned());
                (10, None)
            }
            Entry::Occupied(old) => (5, Some(old.into_mut())),
        }
    }
}
pub(crate) fn special(p: &Path, m: &Metadata) -> Result<(u8, String)> {
    if m.is_symlink() {
        let dest = fs::read_link(p)?
            .into_os_string()
            .into_string()
            .map_err(|_| anyhow::anyhow!("non UTF-8 link"))?;
        return Ok((4, dest.replace(std::path::MAIN_SEPARATOR, "/")));
    }
    #[cfg(unix)]
    {
        use std::os::unix::fs::{FileTypeExt, MetadataExt};
        let t = m.file_type();
        if t.is_fifo() {
            return Ok((6, String::new()));
        }
        if t.is_socket() {
            return Ok((7, String::new()));
        }
        if t.is_block_device() || t.is_char_device() {
            return Ok((
                if t.is_block_device() { 8 } else { 9 },
                m.rdev().to_string(),
            ));
        }
    }
    anyhow::bail!("unsupported object")
}

#[derive(Default)]
pub(crate) struct Pending {
    primaries: HashSet<String>,
    directories: Vec<(String, std::time::SystemTime)>,
    entries: Vec<(String, u8, String)>,
    bytes: usize,
}
impl Pending {
    pub(crate) fn stamp(&mut self, path: String, time: std::time::SystemTime) -> Result<()> {
        self.reserve(path.len())?;
        self.directories.push((path, time));
        Ok(())
    }
    pub(crate) fn primary(&mut self, name: &str) -> Result<()> {
        self.reserve(name.len())?;
        self.primaries.insert(name.to_owned());
        Ok(())
    }
    fn reserve(&mut self, n: usize) -> Result<()> {
        self.bytes += n + 64;
        ensure!(self.bytes <= crate::index::LIMIT, "too many deferred links");
        Ok(())
    }
    pub(crate) fn add(
        &mut self,
        name: String,
        kind: u8,
        target: String,
        write: bool,
    ) -> Result<()> {
        ensure!(!target.contains('\0'));
        match kind {
            4 => ensure!(!target.is_empty()),
            5 => ensure!(self.primaries.contains(&target), "invalid hardlink"),
            6 | 7 => ensure!(target.is_empty()),
            8 | 9 => {}
            _ => anyhow::bail!("invalid node"),
        }
        if write {
            self.reserve(name.len() + target.len())?;
            self.entries.push((name, kind, target));
        }
        Ok(())
    }
    pub(crate) fn restore(self, root: &Path) -> Result<()> {
        let fat = self.entries.iter().any(|e| matches!(e.1, 4 | 5))
            && crate::portable_links::enabled(root)?;
        for (name, kind, target) in self.entries.iter().filter(|e| e.1 != 4).chain(
            self.entries
                .iter()
                .filter(|e| cfg!(unix) && !fat && e.1 == 4),
        ) {
            crate::control::checkpoint()?;
            let path = root.join(name);
            if *kind == 5 {
                let src = root.join(target);
                ensure!(
                    src.symlink_metadata()?.is_file(),
                    "missing original hardlink"
                );
                if fat {
                    crate::portable_links::copy(&src, &path)?;
                    crate::portable_links::notice(true, name);
                } else {
                    fs::hard_link(src, path)?;
                }
                continue;
            }
            if *kind == 4 && safe(name, target) {
                #[cfg(unix)]
                let created = std::os::unix::fs::symlink(target, &path);
                #[cfg(windows)]
                let created = windows_link(&path, target);
                if created.is_ok() {
                    continue;
                }
            }
            #[cfg(unix)]
            if *kind == 6 {
                use std::os::unix::ffi::OsStrExt;
                let c = std::ffi::CString::new(path.as_os_str().as_bytes())?;
                // Создаётся только именованный канал внутри нового дерева.
                if unsafe { libc::mkfifo(c.as_ptr(), 0o600) } == 0 {
                    continue;
                }
            }
            let label = match kind {
                4 => "symlink",
                6 => "fifo",
                7 => "socket",
                8 => "block-device",
                9 => "char-device",
                _ => unreachable!(),
            };
            writeln!(File::create_new(&path)?, "ZYL {label} {target:?}")
                .context("cannot save description")?;
            eprintln!("warning: {name:?} saved as inactive {label} description");
        }
        if fat {
            crate::portable_links::restore(
                root,
                self.entries
                    .iter()
                    .filter(|e| e.1 == 4)
                    .map(|e| (e.0.as_str(), e.2.as_str())),
            )?;
        }
        #[cfg(windows)]
        if !fat {
            restore_windows_links(root, &self.entries)?;
        }
        for (path, time) in self.directories {
            fs::set_times(root.join(path), fs::FileTimes::new().set_modified(time))?;
        }
        Ok(())
    }
}
/// NTFS требует указать тип ссылки при создании. Отложенные цели могут
/// оказаться каталогами, даже если их имя появляется в архиве позже.
#[cfg(windows)]
fn restore_windows_links(root: &Path, entries: &[(String, u8, String)]) -> Result<()> {
    let mut pending: Vec<_> = entries.iter().filter(|e| e.1 == 4).collect();
    for _ in 0..40 {
        let count = pending.len();
        let mut deferred = Vec::new();
        for entry in pending {
            crate::control::checkpoint()?;
            let (name, _, target) = entry;
            let path = root.join(name);
            if safe(name, target) {
                if !path.parent().context("no parent")?.join(target).exists() {
                    deferred.push(entry);
                    continue;
                }
                match windows_link(&path, target) {
                    Ok(()) => continue,
                    Err(e) if RETRY.get().is_some() => return Err(e.into()),
                    Err(_) => {}
                }
            }
            inactive_link(&path, target)?;
        }
        pending = deferred;
        if pending.len() == count || pending.is_empty() {
            break;
        }
    }
    for (name, _, target) in pending {
        inactive_link(&root.join(name), target)?;
    }
    Ok(())
}

#[cfg(windows)]
fn inactive_link(path: &Path, target: &str) -> Result<()> {
    writeln!(File::create_new(path)?, "ZYL symlink {target:?}")?;
    eprintln!("warning: {path:?} saved as inactive symlink description");
    Ok(())
}

#[cfg(windows)]
type LinkRetry = fn(&Path, &str, bool) -> std::io::Result<()>;
#[cfg(windows)]
static RETRY: std::sync::OnceLock<LinkRetry> = std::sync::OnceLock::new();

/// Устанавливает обработчик нехватки привилегии создания ссылок для
/// оконного клиента. Повторная регистрация не заменяет первый обработчик.
#[cfg(windows)]
pub fn set_link_retry(handler: LinkRetry) {
    let _ = RETRY.set(handler);
}

/// NTFS сохраняет строку относительной цели буквально. Обратные косые
/// черты нужны именно при создании ссылки, в архиве остаются обычные.
#[cfg(windows)]
pub(crate) fn windows_link(path: &Path, target: &str) -> std::io::Result<()> {
    use std::os::windows::fs::{symlink_dir, symlink_file};
    let parent = path.parent().ok_or(std::io::ErrorKind::InvalidInput)?;
    let local = target.replace('/', "\\");
    let dir = parent.join(&local).is_dir();
    let result = if dir {
        symlink_dir(&local, path)
    } else {
        symlink_file(&local, path)
    };
    match result {
        Err(e) if matches!(e.raw_os_error(), Some(1314 | 5)) => match RETRY.get() {
            Some(retry) => retry(path, &local, dir),
            None => Err(e),
        },
        other => other,
    }
}
pub(crate) fn safe(name: &str, dest: &str) -> bool {
    safe_at_depth(name.matches('/').count(), dest)
}

/// Проверяет относительный путь от каталога заданной глубины внутри архива.
pub(crate) fn safe_at_depth(mut depth: usize, dest: &str) -> bool {
    if dest.starts_with('/') || dest.contains(['\\', ':']) {
        return false;
    }
    let mut named = false;
    for part in dest.split('/') {
        match part {
            "." | "" => {}
            ".." if !named && depth > 0 => depth -= 1,
            ".." => return false,
            _ if crate::validate(part).is_err() => return false,
            _ => named = true,
        }
    }
    true
}
