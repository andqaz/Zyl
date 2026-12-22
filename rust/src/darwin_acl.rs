//! Обмен ACL macOS с архивами Go через ATTR_CMN_EXTENDED_SECURITY.
//! Работа идёт с открытым файлом, без повторного разрешения пути при записи.
use anyhow::{Result, ensure};
use byteorder::{ByteOrder, LittleEndian as Le, WriteBytesExt};
use std::{fs::File, io, os::fd::AsRawFd};

pub(crate) const KEY: &[u8] = b"ZYL:DarwinACL";
const LIMIT: usize = 32768;
const HEADER: usize = 44;
const ACE: usize = 24;

fn spec() -> libc::attrlist {
    libc::attrlist {
        bitmapcount: 5,
        reserved: 0,
        commonattr: libc::ATTR_CMN_EXTENDED_SECURITY,
        volattr: 0,
        dirattr: 0,
        fileattr: 0,
        forkattr: 0,
    }
}

fn validate(acl: &[u8]) -> Result<()> {
    ensure!(
        (HEADER..=LIMIT).contains(&acl.len())
            && Le::read_u32(acl) == 0x012cc16d
            && HEADER + ACE * Le::read_u32(&acl[36..]) as usize == acl.len(),
        "invalid Darwin ACL"
    );
    Ok(())
}

/// Добавляет запись ACL только при наличии списка доступа.
pub(crate) fn capture(file: &File, attrs: &mut Vec<u8>) -> Result<()> {
    let mut fields = spec();
    let mut buf = [0u8; LIMIT];
    // SAFETY: фиксированный буфер и описание единственного поля живут до возврата.
    if unsafe {
        libc::fgetattrlist(
            file.as_raw_fd(),
            (&raw mut fields).cast(),
            buf.as_mut_ptr().cast(),
            buf.len(),
            0,
        )
    } != 0
    {
        let e = io::Error::last_os_error();
        if matches!(e.raw_os_error(), Some(libc::ENOTSUP | libc::ENOATTR)) {
            return Ok(());
        }
        return Err(e.into());
    }
    let n = Le::read_u32(&buf) as usize;
    let offset = 4 + Le::read_u32(&buf[4..]) as usize;
    let len = Le::read_u32(&buf[8..]) as usize;
    if len == 0 {
        return Ok(());
    }
    ensure!(
        n <= LIMIT && offset >= 12 && offset + len <= n && len >= HEADER,
        "invalid ACL extent"
    );
    let acl = &buf[offset..offset + len];
    if Le::read_u32(&acl[36..]) == u32::MAX {
        return Ok(());
    }
    validate(acl)?;
    attrs.write_u16::<Le>(KEY.len() as u16)?;
    attrs.write_u32::<Le>(len as u32)?;
    attrs.extend_from_slice(KEY);
    attrs.extend_from_slice(acl);
    Ok(())
}

/// Восстанавливает проверенную запись при явном выборе нативных метаданных.
pub(crate) fn apply(file: &File, acl: &[u8]) -> Result<()> {
    validate(acl)?;
    let mut data = Vec::with_capacity(8 + acl.len());
    data.write_u32::<Le>(8)?;
    data.write_u32::<Le>(acl.len() as u32)?;
    data.extend_from_slice(acl);
    let mut fields = spec();
    // SAFETY: attrreference указывает на ACL внутри передаваемого буфера.
    if unsafe {
        libc::fsetattrlist(
            file.as_raw_fd(),
            (&raw mut fields).cast(),
            data.as_mut_ptr().cast(),
            data.len(),
            0,
        )
    } != 0
    {
        return Err(io::Error::last_os_error().into());
    }
    Ok(())
}
