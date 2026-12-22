//! Заголовки RAR 4, метаданные, имена Unicode и ссылки. Записи LZ 2.9
//! передаются декодеру с сохранением контекста Solid.
use super::{
    MemberMeta, Row,
    native::{Archive, Entry, Index, LIMIT},
};
use anyhow::{Context, Result, ensure};
use std::{
    collections::HashSet,
    fs::File,
    io::{Read, Seek, SeekFrom},
};
use time::OffsetDateTime;

fn small(b: &[u8]) -> usize {
    u16::from_le_bytes([b[0], b[1]]) as usize
}
fn word(b: &[u8]) -> u32 {
    u32::from_le_bytes([b[0], b[1], b[2], b[3]])
}
pub(super) fn index(
    mut file: File,
    index: usize,
    password: Option<&[u8]>,
) -> Result<Option<Index>> {
    let len = file.metadata()?.len();
    file.seek(SeekFrom::Start(7))?;
    let mut main = false;
    let mut encrypted = false;
    let mut solid15 = false;
    let more;
    let mut entries = Vec::new();
    let mut rows = vec![];
    let mut details = vec![];
    let mut names = HashSet::new();
    let mut budget = 128 << 20;
    let mut total = 0;
    loop {
        // Ранние версии RAR не всегда добавляли блок EndArc.
        if main && !entries.is_empty() && file.stream_position()? == len {
            more = entries.last().is_some_and(|e: &Entry| e.split & 2 != 0);
            break;
        }
        let h = if encrypted {
            super::classic_crypto::header(&mut file, password)?
        } else {
            let mut prefix = [0; 7];
            file.read_exact(&mut prefix)?;
            let size = small(&prefix[5..]);
            ensure!(size >= 7);
            let mut h = prefix.to_vec();
            h.resize(size, 0);
            file.read_exact(&mut h[7..])?;
            h
        };
        let flags = small(&h[3..]);
        let n = h.len();
        ensure!(n <= budget);
        budget -= n;
        // У старого подблока UNIX_OWNER контрольная сумма включает и данные.
        // Имена владельца проверяем, права текущего пользователя не меняем.
        if main && h[2] == 0x77 && n == 18 && flags & 0x8000 != 0 && small(&h[11..]) == 0x101 {
            let size = word(&h[7..]) as usize;
            ensure!(size == small(&h[14..]) + small(&h[16..]) && size <= budget);
            budget -= size;
            let mut content = h[2..].to_vec();
            content.resize(n - 2 + size, 0);
            file.read_exact(&mut content[n - 2..])?;
            ensure!(
                small(&h) == zyl_codecs::crc32::hash(&content) as usize & 65535,
                "RAR owner checksum"
            );
            continue;
        }
        ensure!(
            small(&h) == zyl_codecs::crc32::hash(&h[2..]) as usize & 65535,
            "RAR4 header checksum"
        );
        match h[2] {
            0x73 => {
                ensure!(!main && n >= 13);
                main = true;
                encrypted = flags & 0x80 != 0;
                solid15 = flags & 8 != 0;

                continue;
            }
            0x7b => {
                ensure!(main);
                more = flags & 1 != 0;
                break;
            }
            0x78 if main && flags & 0x8000 != 0 && n >= 11 => {
                let skip = word(&h[7..]) as u64;
                let offset = file.stream_position()?;
                ensure!(skip <= len - offset);
                file.seek(SeekFrom::Start(offset + skip))?;
                continue;
            }
            0x7a if main && flags & 0x8000 != 0 && n >= 32 => {
                // Пропускаем только известные служебные подблоки, не файловые потоки.
                let name = h
                    .get(32..32 + small(&h[26..]))
                    .context("short RAR service name")?;
                if !matches!(name, b"CMT" | b"RR" | b"RARS" | b"QO") {
                    return Ok(None);
                }
                let offset = file.stream_position()?;
                let skip = word(&h[7..]) as u64;
                ensure!(flags & 0x103 == 0 && skip <= len - offset);
                file.seek(SeekFrom::Start(offset + skip))?;
                continue;
            }
            0x74 => ensure!(main && n >= 32 && flags & 0x8000 != 0),
            _ => return Ok(None),
        }
        if flags & 8 != 0 || !(48..=53).contains(&h[25]) {
            return Ok(None);
        }
        let offset = file.stream_position()?;
        let mut packed = word(&h[7..]) as u64;
        let mut size = word(&h[11..]) as u64;
        let mut name_at = 32;
        if flags & 0x100 != 0 {
            ensure!(n >= 40, "short RAR4 large header");
            packed |= u64::from(word(&h[32..])) << 32;
            size |= u64::from(word(&h[36..])) << 32;
            name_at = 40;
        }
        ensure!(
            packed <= len - offset && size <= 1 << 44,
            "invalid RAR4 lengths"
        );
        let packed = usize::try_from(packed)?;
        let stored = h[25] == 48;
        let dir = flags & 0xe0 == 0xe0;
        if (packed as u64 > LIMIT || size > LIMIT) && h[24] != 29 && (!stored || flags & 4 != 0)
            || !stored && !matches!(h[24], 15 | 20 | 26 | 29)
            || !stored && h[24] != 29 && size > LIMIT
        {
            return Ok(None);
        }
        let attr = word(&h[28..]);
        let unix = h[15] == 3;
        let count = small(&h[26..]);
        let old_password = flags & 4 != 0 && h[24] == 15;
        let salt = if flags & 4 != 0 && !old_password {
            if flags & 0x400 == 0 || h[24] < 29 {
                return Ok(None);
            }
            Some(
                h.get(name_at + count..name_at + 8 + count)
                    .context("short RAR salt")?
                    .try_into()?,
            )
        } else {
            None
        };
        let raw = h.get(name_at..name_at + count).context("short RAR4 name")?;
        if unix && !matches!(attr & 0o170000, 0 | 0o100000 | 0o040000 | 0o120000) {
            return Ok(None);
        }
        let link = if unix && attr & 0o170000 == 0o120000 {
            if !stored
                || salt.is_some()
                || packed as u64 != size
                || !(1..=65536).contains(&packed)
                || flags & 3 != 0
            {
                return Ok(None);
            }
            let mut bytes = vec![0; packed];
            file.read_exact(&mut bytes)?;
            ensure!(
                zyl_codecs::crc32::hash(&bytes) == word(&h[16..]),
                "RAR4 link checksum"
            );
            Some((4, bytes))
        } else {
            None
        };
        let name = if flags & 0x200 != 0 {
            super::unicode::decode(raw)?
        } else {
            crate::zip_names::classic_name(raw)?
        }
        .replace('\\', "/");
        let name = if dir {
            name.trim_end_matches('/').to_owned()
        } else {
            name
        };
        for part in name.split('/') {
            crate::validate(part)?
        }
        ensure!(names.insert(name.clone()) && entries.len() < 1_000_000);
        total += size;
        ensure!(total <= 1 << 44);
        ensure!(packed as u64 <= len - offset && (!dir || size == 0 && packed == 0));
        let ts = word(&h[20..]);
        let mut meta = MemberMeta::zip(
            zip::DateTime::try_from_msdos((ts >> 16) as u16, ts as u16).ok(),
            unix.then_some(attr & 0o777),
        );
        if !unix && attr & 1 != 0 && !dir {
            meta.mode = Some(0o444)
        }
        let day = meta.modified.map_or(0, |t| {
            let d = OffsetDateTime::from(t);
            d.year() as u32 * 10000 + d.month() as u32 * 100 + d.day() as u32
        });
        rows.push(Row {
            name,
            size,
            directory: dir,
            encrypted: encrypted || salt.is_some() || old_password,
            day,
        });
        details.push((raw.to_vec(), meta));
        entries.push(Entry {
            version: h[24],
            old_password,
            digest: None,
            salt,
            link,
            pieces: vec![super::parts::Piece {
                file: index,
                position: offset,
                digest: None,
                length: packed,
                crc: if flags & 2 != 0 && !(h[24] == 15 && word(&h[16..]) == u32::MAX) {
                    Some(word(&h[16..]))
                } else {
                    None
                },
            }],
            split: (flags & 3) as u8,
            packed,
            window: 65536 << ((flags >> 5) & 7),
            solid: if h[24] == 15 {
                solid15 && !entries.is_empty()
            } else {
                flags & 16 != 0
            },
            stored,
            crypt: None,
            crc: Some(word(&h[16..])),
        });
        file.seek(SeekFrom::Start(offset + packed as u64))?;
    }
    Ok(Some((
        Archive {
            files: vec![file],
            more,
            entries,
            classic: true,
            password: password.map(|p| zeroize::Zeroizing::new(p.to_vec())),
        },
        rows,
        details,
    )))
}
