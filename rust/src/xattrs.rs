//! Обмен расширенными атрибутами через уже открытый дескриптор.
//! ACL записываются только в нативном режиме, не затрагивая привилегированные атрибуты.
use anyhow::{Result, ensure};
use byteorder::{LittleEndian as Le, WriteBytesExt};
use std::{ffi::CString, fs::File, io, os::fd::AsRawFd};

fn allowed(key: &[u8]) -> bool {
    (cfg!(target_os = "linux")
        && matches!(
            key,
            b"system.posix_acl_access" | b"system.posix_acl_default"
        ))
        || key.starts_with(b"user.")
        || (cfg!(target_os = "macos")
            && (key.starts_with(b"com.apple.metadata:")
                || matches!(
                    key,
                    b"com.apple.FinderInfo" | b"com.apple.ResourceFork" | b"com.apple.quarantine"
                )))
}

fn query(f: &File, key: Option<&CString>, buf: &mut [u8]) -> io::Result<usize> {
    let fd = f.as_raw_fd();
    let data = buf.as_mut_ptr().cast();
    // При длине 0 ядро сообщает требуемую длину. Буфер принадлежит вызову.
    #[cfg(target_os = "macos")]
    let n = unsafe {
        match key {
            Some(k) => libc::fgetxattr(fd, k.as_ptr(), data, buf.len(), 0, 0),
            None => libc::flistxattr(fd, data.cast(), buf.len(), 0),
        }
    };
    #[cfg(target_os = "linux")]
    let n = unsafe {
        match key {
            Some(k) => libc::fgetxattr(fd, k.as_ptr(), data, buf.len()),
            None => libc::flistxattr(fd, data.cast(), buf.len()),
        }
    };
    if n < 0 {
        return Err(io::Error::last_os_error());
    }
    Ok(n as usize)
}
pub(crate) fn capture(f: &File) -> Result<Vec<u8>> {
    let mut result = Vec::new();
    #[cfg(target_os = "macos")]
    crate::darwin_acl::capture(f, &mut result)?;
    let size = match query(f, None, &mut []) {
        Ok(n) => n,
        Err(e) if e.raw_os_error() == Some(libc::ENOTSUP) => return Ok(result),
        Err(e) => return Err(e.into()),
    };
    if size == 0 {
        return Ok(result);
    }
    ensure!(size <= 16 << 20);
    let mut names = vec![0; size];
    ensure!(
        query(f, None, &mut names)? == size,
        "attribute names changed"
    );
    let mut keys = names
        .split(|b| *b == 0)
        .filter(|k| allowed(k))
        .collect::<Vec<_>>();
    ensure!(keys.len() + usize::from(!result.is_empty()) <= 4096);
    keys.sort_unstable();
    for key in keys {
        let c = CString::new(key)?;
        let len = query(f, Some(&c), &mut [])?;
        ensure!(len <= 16 << 20 && result.len() + len + key.len() + 6 <= 16 << 20);
        result.write_u16::<Le>(key.len().try_into()?)?;
        result.write_u32::<Le>(len as u32)?;
        result.extend(key);
        let at = result.len();
        result.resize(at + len, 0);
        ensure!(
            query(f, Some(&c), &mut result[at..])? == len,
            "attribute size changed"
        );
    }
    Ok(result)
}
pub(crate) fn apply(f: &File, key: &[u8], value: &[u8]) -> Result<()> {
    #[cfg(target_os = "macos")]
    if key == crate::darwin_acl::KEY {
        return crate::darwin_acl::apply(f, value);
    }
    ensure!(allowed(key), "unsupported native attribute");
    let c = CString::new(key)?;
    let fd = f.as_raw_fd();
    let data = value.as_ptr().cast();
    // Оба указателя действительны до возврата системного вызова.
    #[cfg(target_os = "macos")]
    let rc = unsafe { libc::fsetxattr(fd, c.as_ptr(), data, value.len(), 0, 0) };
    #[cfg(target_os = "linux")]
    let rc = unsafe { libc::fsetxattr(fd, c.as_ptr(), data, value.len(), 0) };
    if rc != 0 {
        return Err(io::Error::last_os_error().into());
    }
    Ok(())
}
