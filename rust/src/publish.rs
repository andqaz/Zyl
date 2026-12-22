//! Публикация каталога без замены чужих файлов даже при конкурентном извлечении.
use anyhow::{Context, Result};
use std::{
    fs, io,
    path::{Path, PathBuf},
};
#[cfg(unix)]
fn exclusive(from: &Path, to: &Path) -> io::Result<()> {
    use std::{ffi::CString, os::unix::ffi::OsStrExt};
    let from = CString::new(from.as_os_str().as_bytes())?;
    let to = CString::new(to.as_os_str().as_bytes())?;
    // Оба пути остаются валидными до возврата системного вызова. Проверка существования
    // и переименование обязаны выполняться атомарно на файловой системе назначения.
    #[cfg(target_os = "linux")]
    let rc = unsafe {
        libc::renameat2(
            libc::AT_FDCWD,
            from.as_ptr(),
            libc::AT_FDCWD,
            to.as_ptr(),
            libc::RENAME_NOREPLACE,
        )
    };
    #[cfg(target_os = "macos")]
    let rc = unsafe { libc::renamex_np(from.as_ptr(), to.as_ptr(), libc::RENAME_EXCL) };
    if rc != 0 {
        return Err(io::Error::last_os_error());
    }
    Ok(())
}
#[cfg(windows)]
fn exclusive(from: &Path, to: &Path) -> io::Result<()> {
    use std::os::windows::ffi::OsStrExt;
    use windows_sys::Win32::Storage::FileSystem::MoveFileW;
    let wide = |path: &Path| {
        path.as_os_str()
            .encode_wide()
            .chain([0])
            .collect::<Vec<_>>()
    };
    let a = wide(from);
    let b = wide(to);
    if a[..a.len() - 1].contains(&0) || b[..b.len() - 1].contains(&0) {
        return Err(io::ErrorKind::InvalidInput.into());
    }
    // MoveFileW не заменяет существующий объект. Обе строки завершаются нулём.
    if unsafe { MoveFileW(a.as_ptr(), b.as_ptr()) } == 0 {
        return Err(io::Error::last_os_error());
    }
    Ok(())
}
// Удаление верхнего каталога может направить ссылку ../name за пределы дерева.
pub(crate) fn can_promote(root: &Path) -> Result<bool> {
    let mut dirs = vec![root.to_owned()];
    while let Some(dir) = dirs.pop() {
        crate::control::checkpoint()?;
        for entry in fs::read_dir(dir)? {
            let item = entry?;
            let kind = item.file_type()?;
            if kind.is_symlink() {
                return Ok(false);
            }
            if kind.is_dir() {
                dirs.push(item.path())
            }
        }
    }
    Ok(true)
}
pub(crate) fn directory(stage: &Path, target: &Path, smart: bool, wrap: bool) -> Result<PathBuf> {
    crate::control::checkpoint()?;
    let mut src = stage.to_owned();
    let mut dst = target.to_owned();
    if smart && !wrap {
        let mut items = fs::read_dir(stage)?;
        if let Some(entry) = items.next().transpose()?
            && items.next().transpose()?.is_none()
            && entry.file_type()?.is_dir()
            && can_promote(&entry.path())?
        {
            src = entry.path();
            dst.set_file_name(entry.file_name());
        }
    }
    let mut candidate = dst.clone();
    for n in 2..=100001 {
        match exclusive(&src, &candidate) {
            Ok(()) => return Ok(candidate),
            #[cfg(target_os = "macos")]
            Err(e)
                if e.raw_os_error() == Some(libc::ENOTSUP)
                    && crate::portable_links::enabled(&src)?
                    && !candidate.try_exists()? =>
            {
                // Драйверы FAT не реализуют RENAME_EXCL. Резервируем имя через
                // mkdir. rename может заменить только пустую папку на этом томе.
                fs::create_dir(&candidate)?;
                if let Err(error) = fs::rename(&src, &candidate) {
                    fs::remove_dir(&candidate).context("cannot release reserved directory")?;
                    return Err(error.into());
                }
                return Ok(candidate);
            }
            Err(e) if smart && candidate.try_exists()? => {
                let mut name = dst.file_name().context("missing name")?.to_owned();
                name.push(format!(" ({n})"));
                candidate.set_file_name(name);
                if n == 100001 {
                    return Err(e.into());
                }
            }
            Err(e) => return Err(e.into()),
        }
    }
    anyhow::bail!("name limit")
}
