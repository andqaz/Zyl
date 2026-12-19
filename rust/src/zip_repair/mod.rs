//! Восстановление ZIP по локальным записям. Проверенные сжатые данные
//! переносятся без перекодирования, центральный каталог строится заново.
mod scan;
use anyhow::{Result, ensure};
use byteorder::{LittleEndian as Le, WriteBytesExt};
use scan::Entry;
use std::{
    collections::HashSet,
    fs::File,
    io::{self, Read, Seek, SeekFrom, Write},
    path::Path,
};

fn header(out: &mut impl Write, e: &Entry, offset: Option<u64>) -> Result<()> {
    let wide = e.packed >= u32::MAX as u64 || e.size >= u32::MAX as u64;
    let far = offset.is_some_and(|v| v >= u32::MAX as u64);
    let version = if wide || far { 45 } else { 20 };
    if offset.is_some() {
        out.write_all(b"PK\x01\x02")?;
        out.write_u16::<Le>(version)?;
    } else {
        out.write_all(b"PK\x03\x04")?;
    }
    out.write_u16::<Le>(version)?;
    out.write_u16::<Le>(0x800)?;
    out.write_u16::<Le>(e.method)?;
    out.write_u32::<Le>(e.stamp)?;
    out.write_u32::<Le>(e.crc)?;
    for len in [e.packed, e.size] {
        out.write_u32::<Le>(if wide { u32::MAX } else { len as u32 })?
    }
    out.write_u16::<Le>(e.name.len().try_into()?)?;
    let extra = 16 * u16::from(wide) + 8 * u16::from(far);
    out.write_u16::<Le>(if extra > 0 { extra + 4 } else { 0 })?;
    if let Some(pos) = offset {
        out.write_all(&[0; 6])?;
        out.write_u32::<Le>(if e.name.ends_with('/') { 16 } else { 0 })?;
        out.write_u32::<Le>(pos.try_into().unwrap_or(u32::MAX))?;
    }
    out.write_all(e.name.as_bytes())?;
    if extra > 0 {
        out.write_u16::<Le>(1)?;
        out.write_u16::<Le>(extra)?;
        if wide {
            out.write_u64::<Le>(e.size)?;
            out.write_u64::<Le>(e.packed)?;
        }
        if let Some(pos) = offset.filter(|_| far) {
            out.write_u64::<Le>(pos)?
        }
    }
    Ok(())
}
fn finish(out: &mut File, count: u64, start: u64) -> Result<()> {
    let pos = out.stream_position()?;
    let size = pos - start;
    if count >= u16::MAX as u64 || pos >= u32::MAX as u64 {
        out.write_all(b"PK\x06\x06")?;
        out.write_u64::<Le>(44)?;
        out.write_u16::<Le>(45)?;
        out.write_u16::<Le>(45)?;
        out.write_all(&[0; 8])?;
        for v in [count, count, size, start] {
            out.write_u64::<Le>(v)?
        }
        out.write_all(b"PK\x06\x07")?;
        out.write_all(&[0; 4])?;
        out.write_u64::<Le>(pos)?;
        out.write_u32::<Le>(1)?;
    }
    out.write_all(b"PK\x05\x06")?;
    out.write_all(&[0; 4])?;
    for _ in 0..2 {
        out.write_u16::<Le>(count.try_into().unwrap_or(u16::MAX))?
    }
    for n in [size, start] {
        out.write_u32::<Le>(n.try_into().unwrap_or(u32::MAX))?
    }
    out.write_u16::<Le>(0)?;
    out.sync_all()?;
    Ok(())
}

/// Возвращает число восстановленных и пропущенных записей Store/Deflate.
/// Не заменяет существующий результат и не изменяет повреждённый источник.
pub fn recover(source: &Path, target: &Path) -> Result<(u64, u64)> {
    ensure!(
        target
            .extension()
            .is_some_and(|x| x.eq_ignore_ascii_case("zip"))
            && !target.try_exists()?
    );
    let mut input = File::open(source)?;
    let before = input.metadata()?;
    ensure!(before.is_file());
    let workspace = crate::workspace::Workspace::start(crate::parent(target)?)?;
    let mut temp = tempfile::NamedTempFile::new_in(workspace.path())?;
    let out = temp.as_file_mut();
    let mut catalog = tempfile::tempfile_in(workspace.path())?;
    let mut names = HashSet::new();
    let (mut pos, mut skipped, mut recovered) = (0, 0, 0);
    let mut bytes = 0;
    while let Some(at) = scan::find(&mut input, pos, before.len(), b"PK\x03\x04")? {
        crate::progress::report("", at - pos);
        pos = at + 4;
        let Some(e) = scan::parse(&mut input, at, before.len())? else {
            skipped += 1;
            continue;
        };
        pos = e.end;
        bytes += e.name.len();
        ensure!(
            bytes <= crate::index::LIMIT && names.len() < 2_000_000,
            "directory too large"
        );
        if !names.insert(e.name.trim_end_matches('/').to_lowercase()) {
            skipped += 1;
            continue;
        }
        header(&mut catalog, &e, Some(out.stream_position()?))?;
        header(out, &e, None)?;
        input.seek(SeekFrom::Start(e.data))?;
        ensure!(io::copy(&mut (&mut input).take(e.packed), out)? == e.packed);
        recovered += 1;
    }
    ensure!(recovered > 0, "no intact ZIP entries");
    let start = out.stream_position()?;
    catalog.rewind()?;
    io::copy(&mut catalog, out)?;
    finish(out, recovered, start)?;
    let after = input.metadata()?;
    ensure!(
        before.len() == after.len() && before.modified()? == after.modified()?,
        "source changed"
    );
    crate::zip_io::extract(temp.reopen()?, None, false, None)?;
    temp.persist_noclobber(target)?;
    Ok((recovered, skipped))
}
