//! Выделенные диапазоны разреженных файлов. None означает сплошной файл,
//! а пустой список диапазонов обозначает файл целиком из незанятой области.
use std::{
    fs::{File, Metadata},
    io,
};
pub(crate) const MAX_RUNS: usize = 1 << 18;
type Runs = Vec<(u64, u64)>;

#[cfg(unix)]
pub(crate) fn ranges(f: &File, m: &Metadata) -> io::Result<Option<Runs>> {
    use std::{os::fd::AsRawFd, os::unix::fs::MetadataExt};
    if m.len() == 0 || m.blocks().saturating_mul(512) >= m.len() {
        return Ok(None);
    }
    let fallback = || {
        use std::io::Seek;
        let mut file = f;
        file.rewind()?;
        Ok(None)
    };
    let mut runs = vec![];
    let mut pos = 0;
    while pos < m.len() {
        // Дескриптор принадлежит вызывающей функции. Чтение после запроса
        // начинается с явного позиционирования на нужный диапазон.
        let at = unsafe { libc::lseek(f.as_raw_fd(), pos as i64, libc::SEEK_DATA) };
        if at < 0 {
            let err = io::Error::last_os_error();
            match err.raw_os_error() {
                Some(libc::ENXIO) => break,
                Some(libc::EINVAL | libc::ENOTSUP) => return fallback(),
                _ => return Err(err),
            }
        }
        let end = unsafe { libc::lseek(f.as_raw_fd(), at, libc::SEEK_HOLE) };
        if end < 0 {
            return Err(io::Error::last_os_error());
        }
        if (at as u64) < pos || end <= at || end as u64 > m.len() {
            return Err(io::Error::other("invalid extent"));
        }
        if runs.len() == MAX_RUNS {
            return fallback();
        }
        runs.push((at as u64, (end - at) as u64));
        pos = end as u64;
    }
    Ok(Some(runs))
}

#[cfg(windows)]
use std::os::windows::io::AsRawHandle;
#[cfg(windows)]
use windows_sys::Win32::{
    Foundation::ERROR_MORE_DATA,
    Storage::FileSystem::FILE_ATTRIBUTE_SPARSE_FILE,
    System::{
        IO::DeviceIoControl,
        Ioctl::{FSCTL_QUERY_ALLOCATED_RANGES, FSCTL_SET_SPARSE},
    },
};

#[cfg(windows)]
pub(crate) fn ranges(f: &File, m: &Metadata) -> io::Result<Option<Runs>> {
    use std::os::windows::fs::MetadataExt;
    if m.len() == 0 || m.file_attributes() & FILE_ATTRIBUTE_SPARSE_FILE == 0 {
        return Ok(None);
    }
    let mut runs = vec![];
    let mut pos = 0;
    let mut buf = [[0u64; 2]; 128];
    while pos < m.len() {
        let req = [pos, m.len() - pos];
        let mut used = 0;
        // FILE_ALLOCATED_RANGE_BUFFER состоит из двух последовательных 64-битных полей.
        let ok = unsafe {
            DeviceIoControl(
                f.as_raw_handle(),
                FSCTL_QUERY_ALLOCATED_RANGES,
                req.as_ptr().cast(),
                size_of_val(&req) as u32,
                buf.as_mut_ptr().cast(),
                size_of_val(&buf) as u32,
                &mut used,
                std::ptr::null_mut(),
            )
        };
        if ok == 0 {
            let err = io::Error::last_os_error();
            if err.raw_os_error() != Some(ERROR_MORE_DATA as i32) || used == 0 {
                return Err(err);
            }
        }
        if !used.is_multiple_of(16) || used as usize > size_of_val(&buf) {
            return Err(io::Error::other("invalid range buffer"));
        }
        for &[at, len] in &buf[..used as usize / 16] {
            if at < pos || at >= m.len() || len == 0 {
                return Err(io::Error::other("invalid extent"));
            }
            if runs.len() == MAX_RUNS {
                return Ok(None);
            }
            let n = len.min(m.len() - at);
            runs.push((at, n));
            pos = at + n;
        }
        if ok != 0 {
            break;
        }
    }
    Ok(Some(runs))
}

#[cfg(windows)]
pub(crate) fn prepare(f: &File) -> io::Result<()> {
    let mut count = 0;
    // Новый файл принадлежит распаковщику. Разрешаем пропуски до первого seek.
    let ok = unsafe {
        DeviceIoControl(
            f.as_raw_handle(),
            FSCTL_SET_SPARSE,
            std::ptr::null(),
            0,
            std::ptr::null_mut(),
            0,
            &mut count,
            std::ptr::null_mut(),
        )
    };
    if ok == 0 {
        let error = io::Error::last_os_error();
        // На FAT/exFAT доступна только обычная запись нулей.
        if !matches!(error.raw_os_error(), Some(1 | 50)) {
            return Err(error);
        }
    }
    Ok(())
}
