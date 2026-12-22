//! Восстановление ссылок на FAT и exFAT без вызова UAC.
//! Разрешаем только цепочки в закрытом дереве извлечения. Каталоги не копируем.
use anyhow::{Context, Result, ensure};
use std::{
    collections::{HashMap, VecDeque},
    fs::{self, File},
    io,
    path::Path,
};

/// Определяет файловую систему фактической временной папки распаковки.
pub(crate) fn enabled(root: &Path) -> Result<bool> {
    #[cfg(windows)]
    {
        use std::os::windows::{fs::OpenOptionsExt, io::AsRawHandle};
        use windows_sys::Win32::Storage::FileSystem::*;
        let file = File::options()
            .access_mode(FILE_READ_ATTRIBUTES)
            .custom_flags(FILE_FLAG_BACKUP_SEMANTICS)
            .open(root)?;
        let mut name = [0u16; 32];

        if unsafe {
            GetVolumeInformationByHandleW(
                file.as_raw_handle(),
                std::ptr::null_mut(),
                0,
                std::ptr::null_mut(),
                std::ptr::null_mut(),
                std::ptr::null_mut(),
                name.as_mut_ptr(),
                name.len() as u32,
            )
        } == 0
        {
            return Err(io::Error::last_os_error().into());
        }
        let label = String::from_utf16_lossy(&name);
        Ok(matches!(
            label.trim_end_matches('\0').to_ascii_lowercase().as_str(),
            "fat32" | "fat" | "exfat"
        ))
    }
    #[cfg(any(target_os = "linux", target_os = "macos"))]
    {
        use std::os::unix::ffi::OsStrExt;
        let path = std::ffi::CString::new(root.as_os_str().as_bytes())?;
        let mut info = std::mem::MaybeUninit::<libc::statfs>::uninit();
        if unsafe { libc::statfs(path.as_ptr(), info.as_mut_ptr()) } != 0 {
            return Err(io::Error::last_os_error().into());
        }
        let info = unsafe { info.assume_init() };
        #[cfg(target_os = "linux")]
        return Ok(matches!(info.f_type as u32, 0x4d44 | 0x2011_bab0));
        #[cfg(target_os = "macos")]
        return Ok(matches!(
            unsafe { std::ffi::CStr::from_ptr(info.f_fstypename.as_ptr()) }.to_bytes(),
            b"msdos" | b"exfat"
        ));
    }
    #[cfg(not(any(windows, target_os = "linux", target_os = "macos")))]
    Ok(false)
}

/// Не создаём ссылок на диске. Подставляем имена целей по мере разбора пути.
fn resolve(
    root: &Path,
    name: &str,
    links: &HashMap<&str, &str>,
) -> Result<Option<std::path::PathBuf>> {
    let mut tail: VecDeque<_> = name.split('/').collect();
    let mut parts = Vec::new();
    let mut hops = 0;
    while let Some(part) = tail.pop_front() {
        match part {
            "" | "." => continue,
            ".." => {
                if parts.pop().is_none() {
                    return Ok(None);
                }
                continue;
            }
            _ => parts.push(part),
        }
        let key = parts.join("/");
        if let Some(&dest) = links.get(key.as_str()) {
            hops += 1;
            if hops > 40 || dest.is_empty() || !crate::links::safe(&key, dest) {
                return Ok(None);
            }
            parts.pop();
            for component in dest.split('/').rev() {
                tail.push_front(component)
            }
        } else {
            let path = root.join(&key);
            let meta = match path.symlink_metadata() {
                Ok(m) => m,
                Err(e) if e.kind() == io::ErrorKind::NotFound => return Ok(None),
                Err(e) => return Err(e.into()),
            };
            if tail.is_empty() && meta.is_file() {
                ensure!(path.canonicalize()?.starts_with(root), "unsafe link");
                return Ok(Some(path));
            }
            if !meta.is_dir() {
                return Ok(None);
            }
        }
    }
    Ok(None)
}

/// Копирует только обычные файлы, не заменяя существующих записей.
pub(crate) fn restore<'a>(
    root: &Path,
    items: impl Iterator<Item = (&'a str, &'a str)>,
) -> Result<()> {
    let root = root.canonicalize()?;
    let links: HashMap<_, _> = items.collect();
    for name in links.keys() {
        crate::control::checkpoint()?;
        if let Some(source) = resolve(&root, name, &links)? {
            copy(&source, &root.join(name))?;
            notice(true, name);
        } else {
            notice(false, name);
        }
    }
    Ok(())
}

/// Записывает независимую копию в новое имя.
pub(crate) fn copy(source: &Path, dest: &Path) -> Result<()> {
    let mut input = File::open(source)?;
    let size = input.metadata()?.len();
    let parent = dest.parent().context("missing parent")?;
    fs::create_dir_all(parent)?;
    let mut output = File::create_new(dest)?;
    ensure!(
        io::copy(&mut input, &mut output)? == size,
        "incomplete link copy"
    );
    Ok(())
}

/// Удаляет управляющие символы из сообщений клиентам.
pub(crate) fn notice(copied: bool, name: &str) {
    let action = if copied { "COPY" } else { "SKIP" };
    let clean: String = name
        .chars()
        .map(|c| if c.is_control() { ' ' } else { c })
        .collect();

    crate::progress::link_notice(action, &clean);
}
