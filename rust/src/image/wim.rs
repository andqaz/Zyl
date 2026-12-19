//! Чтение однотомных WIM с одним образом и ресурсами Store.
//! Таблица связывает SHA-1 файлов с диапазонами. Сжатые ресурсы и
//! альтернативные потоки передаются совместимому обработчику целиком.
use super::reader::{Image, Item};
use crate::viewer::Row;
use anyhow::{Context, Result, ensure};
use byteorder::{ByteOrder, LittleEndian as Le};
use sha1::{Digest, Sha1};
use std::{
    collections::{HashMap, HashSet},
    fs::File,
    io::{Read, Seek, SeekFrom},
    path::Path,
};
type Hash = [u8; 20];
const MAX_TABLE: u64 = 64 << 20;
const HEADER: usize = 208;
fn range(b: &[u8], limit: u64) -> Result<(u64, u64)> {
    let len = Le::read_u64(b) & 0x00ff_ffff_ffff_ffff;
    let start = Le::read_u64(&b[8..]);
    ensure!(
        start >= HEADER as u64
            && start <= limit
            && len <= limit - start
            && len == Le::read_u64(&b[16..]),
        "invalid WIM resource"
    );
    Ok((start, len))
}
fn metadata(file: &mut File, (at, size): (u64, u64)) -> Result<Vec<u8>> {
    ensure!(size <= MAX_TABLE, "WIM metadata limit");
    file.seek(SeekFrom::Start(at))?;
    let mut data = vec![0; size as usize];
    file.read_exact(&mut data)?;
    Ok(data)
}
/// Читает индекс без загрузки файлов. Нарушения границ и контрольных
/// сумм возвращаются как ошибки до публикации дерева.
pub(crate) fn open(path: &Path) -> Result<Option<Image>> {
    let mut file = File::open(path)?;
    let mut h = [0; HEADER];
    file.read_exact(&mut h)?;
    if &h[..8] != b"MSWIM\0\0\0"
        || Le::read_u32(&h[8..]) != HEADER as u32
        || Le::read_u32(&h[12..]) != 0x10d00
        || Le::read_u32(&h[16..]) & !0x80 != 0
        || Le::read_u32(&h[40..]) != 0x10001
        || Le::read_u32(&h[44..]) != 1
        || h[55] != 2
    {
        return Ok(None);
    }
    let limit = file.metadata()?.len();
    let table = metadata(&mut file, range(&h[48..], limit)?)?;
    ensure!(table.len().is_multiple_of(50), "invalid WIM lookup table");
    let mut resources = HashMap::new();
    let mut tree = None;
    for record in table.as_chunks::<50>().0 {
        if !matches!(record[7], 0 | 2) || Le::read_u16(&record[24..]) != 1 {
            return Ok(None);
        }
        let span = range(record, limit)?;
        let hash: Hash = record[30..].try_into()?;
        if record[7] == 2 {
            ensure!(tree.is_none(), "multiple WIM catalogs");
            let data = metadata(&mut file, span)?;
            ensure!(Sha1::digest(&data)[..] == hash, "WIM catalog checksum");
            tree = Some(data);
        } else {
            ensure!(
                resources.insert(hash, span).is_none(),
                "duplicate WIM resource"
            );
        }
    }
    let data = tree.context("missing WIM catalog")?;
    let first = Le::read_u32(data.get(..4).context("missing WIM security header")?) as usize;
    let root = first.max(8).next_multiple_of(8);
    let mut dirs = vec![(root, String::new())];
    let mut visited = HashSet::new();
    let mut names = HashSet::new();
    let mut budget = 128usize << 20;
    let mut items = Vec::new();
    while let Some((mut pos, base)) = dirs.pop() {
        loop {
            crate::control::checkpoint()?;
            let b = data
                .get(pos..)
                .filter(|b| b.len() >= 8)
                .context("truncated WIM directory")?;
            let size = usize::try_from(Le::read_u64(b))?;
            if size == 0 {
                break;
            }
            ensure!(
                size >= 102 && size <= b.len() && size.is_multiple_of(8) && visited.insert(pos),
                "invalid WIM directory record"
            );
            let record = &b[..size];
            let attr = Le::read_u32(&record[8..]);
            let directory = attr & 16 != 0;
            if attr & 0x400 != 0 || Le::read_u16(&record[96..]) != 0 {
                return Ok(None);
            }
            let sub = usize::try_from(Le::read_u64(&record[16..]))?;
            ensure!(
                sub == 0 || (directory && sub.is_multiple_of(8)),
                "invalid WIM subdirectory"
            );
            let len = Le::read_u16(&record[100..]) as usize;
            ensure!(
                len.is_multiple_of(2) && 102 + len <= size,
                "invalid WIM path length"
            );
            if pos == root {
                ensure!(directory && len == 0, "invalid WIM root");
                if sub != 0 {
                    dirs.push((sub, String::new()))
                }
                break;
            }
            let leaf = char::decode_utf16(
                record[102..102 + len]
                    .as_chunks::<2>()
                    .0
                    .iter()
                    .copied()
                    .map(u16::from_le_bytes),
            )
            .collect::<Result<String, _>>()?;
            crate::validate(&leaf)?;
            budget = budget
                .checked_sub(192 + 3 * (base.len() + leaf.len()))
                .context("WIM path limit")?;
            let name = format!("{base}{leaf}");
            ensure!(names.insert(name.clone()), "duplicate WIM path");
            if sub != 0 {
                dirs.push((sub, format!("{name}/")))
            }
            let hash: Hash = record[64..84].try_into()?;
            let (parts, size, checksum) = if hash == [0; 20] {
                (Vec::new(), 0, None)
            } else {
                ensure!(!directory);
                let span = *resources.get(&hash).context("missing WIM data")?;
                (vec![span], span.1, Some(hash))
            };
            let ticks = Le::read_u64(&record[56..]);
            let modified = if ticks == 0 {
                None
            } else {
                crate::member_meta::MemberMeta::filetime(ticks)
            };
            let day = modified
                .and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok())
                .map_or(0, |t| crate::viewer::date(t.as_secs() as i64));
            items.push(Item {
                meta: crate::member_meta::MemberMeta {
                    modified,
                    mode: None,
                },
                row: Row {
                    name,
                    size,
                    directory,
                    encrypted: false,
                    day,
                },
                parts,
                checksum,
            });
            pos += record.len();
        }
    }
    Ok(Some(Image { file, items }))
}
