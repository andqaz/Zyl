//! Чтение непартиционированных томов FAT12, FAT16 и FAT32 из IMG.
//! Карта кластеров преобразуется в диапазоны для общего читателя образов.
//! Каталоги обрабатываются без рекурсии, повторное использование кластера запрещено.
use super::reader::{Image, Item};
use crate::viewer::Row;
use anyhow::{Context, Result, ensure};
use byteorder::{ByteOrder, LittleEndian as Le};
use std::{
    collections::HashSet,
    fs::File,
    io::{Read, Seek, SeekFrom},
};
const MAX_BYTES: usize = 128 << 20;
struct Volume {
    table: Vec<u8>,
    first: u64,
    cluster: u64,
    count: u32,
    bits: u8,
    used: Vec<bool>,
    budget: usize,
}
impl Volume {
    fn charge(&mut self, n: usize) -> Result<()> {
        self.budget = self
            .budget
            .checked_sub(n)
            .context("FAT catalog too large")?;
        Ok(())
    }
    fn chain(&mut self, mut id: u32, length: Option<u64>) -> Result<Vec<(u64, u64)>> {
        let mut parts: Vec<(u64, u64)> = Vec::new();
        if id == 0 && length == Some(0) {
            return Ok(parts);
        }
        let mut left = length.unwrap_or(MAX_BYTES as u64);
        loop {
            ensure!(
                (2..self.count + 2).contains(&id) && !self.used[id as usize],
                "invalid or shared FAT cluster"
            );
            self.used[id as usize] = true;
            let at = self.first + u64::from(id - 2) * self.cluster;
            ensure!(left > 0, "excess FAT chain");
            let size = self.cluster.min(left);
            left -= size;
            if let Some((start, n)) = parts.last_mut()
                && *start + *n == at
            {
                *n += size
            } else {
                self.charge(16)?;
                parts.push((at, size))
            }
            let off = id as usize * self.bits as usize / 8;
            let b = &self.table[off..];
            let (next, end) = match self.bits {
                12 => (
                    (u32::from(Le::read_u16(b)) >> ((id & 1) * 4)) & 0xfff,
                    0xff8,
                ),
                16 => (u32::from(Le::read_u16(b)), 0xfff8),
                _ => (Le::read_u32(b) & 0x0fff_ffff, 0x0fff_fff8),
            };
            if next >= end {
                break;
            }
            ensure!(next < end - 8, "reserved FAT cluster");
            id = next;
        }
        ensure!(length.is_none() || left == 0, "short FAT chain");
        Ok(parts)
    }
}
#[derive(Default)]
struct LongName {
    units: Vec<u16>,
    index: u8,
    checksum: u8,
}
impl LongName {
    fn push(&mut self, b: &[u8]) -> Result<()> {
        let seq = b[0] & 0x3f;
        ensure!((1..=20).contains(&seq));
        if b[0] & 0x40 != 0 {
            self.index = seq;
            self.checksum = b[13];
            self.units = vec![0; seq as usize * 13]
        }
        ensure!(
            self.index == seq && self.checksum == b[13],
            "invalid FAT name fragment"
        );
        self.index -= 1;
        for (i, offset) in [1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30]
            .into_iter()
            .enumerate()
        {
            self.units[self.index as usize * 13 + i] = Le::read_u16(&b[offset..]);
        }
        Ok(())
    }
    fn finish(self, b: &[u8]) -> Result<String> {
        if !self.units.is_empty() {
            let sum = b[..11]
                .iter()
                .fold(0u8, |n, &v| n.rotate_right(1).wrapping_add(v));
            ensure!(self.index == 0 && sum == self.checksum, "FAT name checksum");
            return Ok(String::from_utf16(
                self.units.split(|&v| v == 0).next().unwrap_or_default(),
            )?);
        }
        let part = |bytes: &[u8], bit: u8| -> Result<String> {
            let mut s = std::str::from_utf8(bytes)?.trim_end_matches(' ').to_owned();
            if b[12] & bit != 0 {
                s.make_ascii_lowercase()
            }
            Ok(s)
        };
        let mut name = part(&b[..8], 8)?;
        let ext = part(&b[8..11], 16)?;
        if !ext.is_empty() {
            name.push('.');
            name.push_str(&ext)
        }
        Ok(name)
    }
}

/// Опознаёт FAT по геометрии и сигнатуре BPB. Незнакомая разметка
/// передаётся прежнему обработчику до извлечения первой записи.
pub(super) fn open(mut file: File) -> Result<Option<Image>> {
    let mut b = [0; 512];
    file.read_exact(&mut b)?;
    if !matches!(b[0], 0xeb | 0xe9)
        || b[510..] != [0x55, 0xaa]
        || (&b[54..57] != b"FAT" && &b[82..85] != b"FAT")
    {
        return Ok(None);
    }
    let word = |i: usize| u64::from(Le::read_u16(&b[i..]));
    let long = |i: usize| u64::from(Le::read_u32(&b[i..]));
    let sector = word(11);
    let group = u64::from(b[13]);
    let copies = u64::from(b[16]);
    let reserved = word(14);
    let total = if word(19) != 0 { word(19) } else { long(32) };
    let fat = if word(22) != 0 { word(22) } else { long(36) };
    ensure!(
        matches!(sector, 512 | 1024 | 2048 | 4096)
            && group.is_power_of_two()
            && (1..=2).contains(&copies)
            && reserved != 0
            && total * sector <= file.metadata()?.len(),
        "invalid FAT geometry"
    );
    let root = reserved + copies * fat;
    let first = root + (word(17) * 32).div_ceil(sector);
    ensure!(first < total);
    let count = ((total - first) / group) as u32;
    let bits = if count < 4085 {
        12
    } else if count < 65525 {
        16
    } else {
        32
    };
    if (bits == 32) != (word(17) == 0) || (bits == 32 && word(40) & 0x80 != 0) {
        return Ok(None);
    }
    let size = ((u64::from(count) + 2) * bits as u64).div_ceil(8);
    ensure!(size <= fat * sector, "short FAT table");
    if size > MAX_BYTES as u64 {
        return Ok(None);
    }
    let mut table = vec![0; size as usize];
    file.seek(SeekFrom::Start(reserved * sector))?;
    file.read_exact(&mut table)?;
    let mut volume = Volume {
        first: first * sector,
        cluster: sector * group,
        table,
        count,
        bits,
        used: vec![false; count as usize + 2],
        budget: MAX_BYTES,
    };
    let parts = if bits == 32 {
        volume.chain(long(44) as u32, None)?
    } else {
        vec![(root * sector, word(17) * 32)]
    };
    let mut dirs = vec![(String::new(), parts)];
    let mut items = Vec::new();
    let mut seen = HashSet::new();
    while let Some((base, parts)) = dirs.pop() {
        let mut lfn = LongName::default();
        'directory: for (start, len) in parts {
            file.seek(SeekFrom::Start(start))?;
            let mut data = vec![0; len as usize];
            file.read_exact(&mut data)?;
            for record in data.as_chunks::<32>().0 {
                crate::control::checkpoint()?;
                if record[0] == 0 {
                    break 'directory;
                }
                if record[0] == 0xe5 {
                    lfn = LongName::default();
                    continue;
                }
                let attr = record[11];
                if attr == 15 {
                    lfn.push(record)?;
                    continue;
                }
                let long = std::mem::take(&mut lfn);
                if attr & 8 != 0
                    || &record[..11] == b".          "
                    || &record[..11] == b"..         "
                {
                    continue;
                }
                if long.units.is_empty() && !record[..11].is_ascii() {
                    return Ok(None);
                }
                let leaf = long.finish(record)?;
                crate::validate(&leaf)?;
                volume.charge(128 + 2 * (base.len() + leaf.len()))?;
                let name = format!("{base}{leaf}");
                ensure!(seen.insert(name.clone()), "duplicate FAT member");
                let mut id = u32::from(Le::read_u16(&record[26..]));
                if bits == 32 {
                    id |= u32::from(Le::read_u16(&record[20..])) << 16
                }
                let directory = attr & 16 != 0;
                let size = u64::from(Le::read_u32(&record[28..]));
                ensure!(!directory || size == 0);
                let mut parts = volume.chain(id, (!directory).then_some(size))?;
                if directory {
                    dirs.push((format!("{name}/"), std::mem::take(&mut parts)))
                }
                let date = u32::from(Le::read_u16(&record[24..]));
                let day = if date == 0 {
                    0
                } else {
                    (1980 + (date >> 9)) * 10000 + ((date >> 5) & 15) * 100 + (date & 31)
                };
                items.push(Item {
                    meta: crate::member_meta::MemberMeta::zip(
                        zip::DateTime::try_from_msdos(date as u16, Le::read_u16(&record[22..]))
                            .ok(),
                        None,
                    ),
                    checksum: None,
                    row: Row {
                        name,
                        directory,
                        size,
                        day,
                        encrypted: false,
                    },
                    parts,
                });
            }
        }
    }
    Ok(Some(Image { file, items }))
}
