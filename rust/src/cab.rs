//! Формирует CAB 1.3 с блоками Store или MSZIP. Таблица папок содержит
//! окончательные смещения только после успешного чтения всех источников.
mod reader;
use anyhow::{Result, ensure};
use byteorder::{ByteOrder, LittleEndian as Le, WriteBytesExt};
pub(crate) use reader::Cabinet;
use std::{
    fs::File,
    io::{Read, Seek, SeekFrom, Write},
    path::{Path, PathBuf},
    time::SystemTime,
};
const BLOCK: usize = 32768;
const MAX_GROUP: u64 = BLOCK as u64 * u16::MAX as u64;
struct Member {
    src: PathBuf,
    name: String,
    size: u32,
    modified: SystemTime,
    readonly: bool,
}
#[derive(Default)]
struct Group {
    size: u64,
    members: Vec<Member>,
}
fn plan(src: &Path, skip_empty: bool) -> Result<Vec<Group>> {
    let mut groups: Vec<Group> = Vec::new();
    let mut files = 0;
    crate::pack::walk(src, &mut |path, name, m, up| {
        if up {
            return Ok(());
        }
        if m.is_dir() {
            ensure!(
                skip_empty || std::fs::read_dir(path)?.next().transpose()?.is_some(),
                "empty directory unsupported in CAB: {name}"
            );
            return Ok(());
        }
        files += 1;
        ensure!(files <= 65535 && m.len() <= MAX_GROUP, "CAB limit exceeded");
        if groups
            .last()
            .is_none_or(|g| g.size + m.len() > BLOCK as u64)
        {
            groups.push(Group::default())
        }
        let group = groups.last_mut().expect("group for member");
        group.size += m.len();
        group.members.push(Member {
            src: path.to_owned(),
            name: name.replace('/', "\\"),
            size: m.len() as u32,
            modified: m.modified()?,
            readonly: m.permissions().readonly(),
        });
        Ok(())
    })?;
    ensure!(
        !groups.is_empty() && groups.len() <= 0xfffd,
        "invalid CAB group count"
    );
    Ok(groups)
}
fn table(out: &mut File, groups: &[Group]) -> Result<()> {
    for (i, g) in groups.iter().enumerate() {
        let mut offset = 0;
        for m in &g.members {
            let t = time::OffsetDateTime::from(m.modified);
            let date = ((t.year().clamp(1980, 2107) - 1980) as u16) << 9
                | (t.month() as u16) << 5
                | t.day() as u16;
            let clock =
                (t.hour() as u16) << 11 | (t.minute() as u16) << 5 | (t.second() / 2) as u16;
            out.write_u32::<Le>(m.size)?;
            out.write_u32::<Le>(offset)?;
            for v in [i as u16, date, clock, 0xa0 | u16::from(m.readonly)] {
                out.write_u16::<Le>(v)?
            }
            out.write_all(m.name.as_bytes())?;
            out.write_all(&[0])?;
            offset += m.size;
        }
    }
    Ok(())
}
fn block(out: &mut File, raw: &[u8], level: u32) -> Result<()> {
    crate::control::checkpoint()?;
    let mut compressed;
    let payload = if level == 0 {
        raw
    } else {
        let mut deflate = crate::codecs::write::DeflateEncoder::new(
            b"CK".to_vec(),
            crate::codecs::Compression::new(level),
        );
        deflate.write_all(raw)?;
        compressed = deflate.finish()?;
        // FDI Windows отклоняет 32-КиБ блоки MSZIP с несколькими
        // несжатыми секциями DEFLATE. Один завершающий блок ограничивает
        // накладные расходы семью байтами, включая префикс CK.
        if compressed.len() > raw.len() + 7 {
            let len = u16::try_from(raw.len())?;
            compressed.clear();
            compressed.extend_from_slice(b"CK\x01");
            compressed.extend_from_slice(&len.to_le_bytes());
            compressed.extend_from_slice(&(!len).to_le_bytes());
            compressed.extend_from_slice(raw);
        }
        compressed.as_slice()
    };
    let lengths = ((raw.len() as u32) << 16) | payload.len() as u32;
    out.write_u32::<Le>(checksum(payload, lengths))?;
    out.write_u32::<Le>(lengths)?;
    out.write_all(payload)?;
    Ok(())
}
fn checksum(payload: &[u8], lengths: u32) -> u32 {
    let (chunks, rest) = payload.as_chunks::<4>();
    let sum = chunks.iter().fold(lengths, |s, b| s ^ Le::read_u32(b));
    // В CAB остаток до четырёх байтов собирается в обратном порядке.
    let tail = rest.iter().fold(0u32, |s, &b| s << 8 | u32::from(b));
    sum ^ tail
}
fn encode(src: &Path, out: &mut File, level: u32, skip: bool) -> Result<()> {
    let groups = plan(src, skip)?;
    let mut header = vec![0; 36 + 8 * groups.len()];
    header[..4].copy_from_slice(b"MSCF");
    let len = header.len() as u32;
    Le::write_u32(&mut header[16..], len);
    header[24..26].copy_from_slice(&[3, 1]);
    Le::write_u16(&mut header[26..], groups.len() as u16);
    Le::write_u16(
        &mut header[28..],
        groups.iter().map(|g| g.members.len() as u16).sum(),
    );
    out.write_all(&header)?;
    table(out, &groups)?;
    let mut buf = [0; BLOCK];
    for (g, row) in groups
        .iter()
        .zip(header[36..].as_chunks_mut::<8>().0.iter_mut())
    {
        Le::write_u32(row, out.stream_position()?.try_into()?);
        Le::write_u16(&mut row[4..], g.size.div_ceil(BLOCK as u64) as u16);
        Le::write_u16(&mut row[6..], u16::from(level != 0));
        let mut used = 0;
        for member in &g.members {
            let mut input = File::open(&member.src)?;
            let mut left = member.size as usize;
            while left != 0 {
                let n = left.min(BLOCK - used);
                input.read_exact(&mut buf[used..used + n])?;
                used += n;
                left -= n;
                if used == BLOCK {
                    block(out, &buf, level)?;
                    used = 0;
                }
            }
            let m = input.metadata()?;
            ensure!(
                m.len() == u64::from(member.size) && m.modified()? == member.modified,
                "input changed"
            );
        }
        if used > 0 {
            block(out, &buf[..used], level)?;
        }
    }
    Le::write_u32(&mut header[8..], out.stream_position()?.try_into()?);
    out.seek(SeekFrom::Start(0))?;
    out.write_all(&header)?;
    out.sync_all()?;
    Ok(())
}
/// Пишет CAB по свободному пути. Отказ при пустой папке можно снять явным
/// параметром skip_empty. При verify данные проверяются встроенным декодером.
pub fn create(src: &Path, dest: &Path, level: u32, skip_empty: bool, verify: bool) -> Result<()> {
    let base = crate::parent(dest)?.canonicalize()?;
    ensure!(level <= 9 && !base.starts_with(src.canonicalize()?) && !dest.try_exists()?);
    let workspace = crate::workspace::Workspace::start(&base)?;
    let mut temp = tempfile::Builder::new()
        .suffix(".cab")
        .tempfile_in(workspace.path())?;
    encode(src, temp.as_file_mut(), level, skip_empty)?;
    let temp = temp.into_temp_path();
    if verify {
        crate::external::extract(&temp, None, false, None)?
    }
    crate::control::checkpoint()?;
    temp.persist_noclobber(dest)?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Seek;

    #[test]
    fn maximum_mszip_block_roundtrip() -> Result<()> {
        let mut state = 1729u32;
        let data: Vec<u8> = (0..BLOCK)
            .map(|_| {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;
                state as u8
            })
            .collect();
        let mut file = tempfile::tempfile()?;
        block(&mut file, &data, 5)?;
        file.rewind()?;
        let mut header = [0; 10];
        file.read_exact(&mut header)?;
        assert_eq!(&header[8..], b"CK");
        assert!(usize::from(Le::read_u16(&header[4..])) <= BLOCK + 7);
        let mut result = Vec::new();
        flate2::read::DeflateDecoder::new(file).read_to_end(&mut result)?;
        assert_eq!(data, result);
        Ok(())
    }
}
