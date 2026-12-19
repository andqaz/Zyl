//! Индекс раннего RAR с сигнатурой RE~^. Читает Store и адаптивное сжатие,
//! включая продолжения томов, комментарии и пустые файлы. В этом формате
//! используется вращающаяся 16-битная сумма вместо CRC32.
use super::{
    MemberMeta, Row,
    native::{Archive, Entry, Index, LIMIT},
    parts::Piece,
};
use anyhow::{Result, ensure};
use byteorder::{ByteOrder, LittleEndian as Le};
use std::{
    collections::HashSet,
    fs::File,
    io::{Read, Seek, SeekFrom},
};

pub(super) fn checksum(data: &[u8]) -> u32 {
    extend_checksum(0, data)
}

// В промежуточном томе сумма относится ко всему префиксу файла.
pub(super) fn extend_checksum(initial: u32, data: &[u8]) -> u32 {
    data.iter().fold(initial as u16, |sum, &v| {
        sum.wrapping_add(u16::from(v)).rotate_left(1)
    }) as u32
}

pub(super) fn index(
    mut file: File,
    volume: usize,
    sig: [u8; 8],
    password: Option<&[u8]>,
) -> Result<Option<Index>> {
    let len = file.metadata()?.len();
    let mut at = Le::read_u16(&sig[4..]) as u64;
    ensure!((7..=len).contains(&at), "invalid RAR 1.3 main header");
    let mut rows = Vec::new();
    let mut meta = Vec::new();
    let mut entries = Vec::new();
    let mut names = HashSet::new();
    let mut budget = 128 << 20;
    let mut more = false;
    while at < len {
        ensure!(!more && entries.len() < 1_000_000);
        file.seek(SeekFrom::Start(at))?;
        let mut header = [0; 21];
        file.read_exact(&mut header)?;
        let packed = Le::read_u32(&header) as u64;
        let size = Le::read_u32(&header[4..]) as u64;
        let crc = Le::read_u16(&header[8..]) as u32;
        let width = Le::read_u16(&header[10..]) as usize;
        let flags = header[17];
        let split = flags & 3;
        let n = header[19] as usize;
        let directory = header[16] & 16 != 0;
        if header[20] > 5 || header[18] > 2 || size > LIMIT || packed > LIMIT {
            return Ok(None);
        }
        ensure!(width >= 21 + n && width <= budget && n > 0);
        budget -= width;
        let offset = at + width as u64;
        ensure!(offset <= len && packed <= len - offset);
        ensure!(!directory || (size == 0 && split == 0));
        let stored = header[20] == 0 || directory;
        ensure!(!stored || split != 0 || size == packed);
        let mut raw = vec![0; n];
        file.read_exact(&mut raw)?;
        let mut name = crate::zip_names::classic_name(&raw)?.replace('\\', "/");
        if directory {
            name.truncate(name.trim_end_matches('/').len());
        }
        for part in name.split('/') {
            crate::validate(part)?
        }
        ensure!(names.insert(name.clone()));
        let ts = Le::read_u32(&header[12..]);
        let info = MemberMeta::zip(
            zip::DateTime::try_from_msdos((ts >> 16) as u16, ts as u16).ok(),
            (header[16] & 1 != 0 && !directory).then_some(0o444),
        );
        let day = info.modified.map_or(0, |t| {
            let d = time::OffsetDateTime::from(t);
            d.year() as u32 * 10000 + d.month() as u32 * 100 + d.day() as u32
        });
        rows.push(Row {
            name,
            size,
            directory,
            encrypted: flags & 4 != 0,
            day,
        });
        meta.push((raw, info));
        more = split & 2 != 0;
        entries.push(Entry {
            version: 13,
            stored,
            old_password: flags & 4 != 0,
            solid: sig[6] & 8 != 0 && !entries.is_empty(),
            window: 0,
            link: None,
            salt: None,
            crypt: None,
            digest: None,
            crc: Some(crc),
            split,
            packed: packed as usize,
            pieces: vec![Piece {
                file: volume,
                position: offset,
                length: packed as usize,
                crc: (more && stored && flags & 4 == 0).then_some(crc),
                digest: None,
            }],
        });
        at = offset + packed;
    }
    Ok(Some((
        Archive {
            files: vec![file],
            password: password.map(|p| zeroize::Zeroizing::new(p.to_vec())),
            entries,
            more,
            classic: true,
        },
        rows,
        meta,
    )))
}
