//! Читает локальные заголовки ZIP без каталога и проверяет CRC и обе длины.
//! Повреждение структуры пропускается, ошибки носителя прерывают восстановление.
use anyhow::Result;
use byteorder::{ByteOrder, LittleEndian as Le};
use std::fs::File;
use std::io::{BufReader, Read, Seek, SeekFrom};
const DESCRIPTOR: &[u8; 4] = b"PK\x07\x08";
pub(super) struct Entry {
    pub name: String,
    pub data: u64,
    pub method: u16,
    pub stamp: u32,
    pub packed: u64,
    pub size: u64,
    pub crc: u32,
    pub end: u64,
}
pub(super) fn find(f: &mut File, mut pos: u64, end: u64, key: &[u8; 4]) -> Result<Option<u64>> {
    let mut buf = [0; 65536];
    while pos + 4 <= end {
        crate::control::checkpoint()?;
        let n = (end - pos).min(buf.len() as u64) as usize;
        f.seek(SeekFrom::Start(pos))?;
        f.read_exact(&mut buf[..n])?;
        if let Some(i) = memchr::memmem::find(&buf[..n], key) {
            return Ok(Some(pos + i as u64));
        }
        pos += n as u64 - 3
    }
    Ok(None)
}
fn zip64(mut extra: &[u8], size: &mut u64, packed: &mut u64) -> Option<()> {
    while extra.len() >= 4 {
        let tag = Le::read_u16(extra);
        let n = Le::read_u16(&extra[2..]) as usize;
        extra = &extra[4..];
        let mut field = extra.get(..n)?;
        if tag == 1 {
            for x in [size, packed] {
                if *x == u32::MAX as u64 {
                    *x = Le::read_u64(field.get(..8)?);
                    field = &field[8..];
                }
            }
            return Some(());
        }
        extra = &extra[n..];
    }
    None
}
fn descriptor(f: &mut File, end: u64, e: &mut Entry, wide: bool) -> Result<bool> {
    let pos = e.data + e.packed;
    let mut b = [0; 24];
    let n = (end - pos).min(24) as usize;
    f.seek(SeekFrom::Start(pos))?;
    f.read_exact(&mut b[..n])?;
    for skip in [0, 4] {
        let len = skip + if wide { 20 } else { 12 };
        if n < len || (skip == 4 && &b[..4] != DESCRIPTOR) {
            continue;
        }
        let d = &b[skip..];
        let lengths = if wide {
            (Le::read_u64(&d[4..]), Le::read_u64(&d[12..]))
        } else {
            (Le::read_u32(&d[4..]) as u64, Le::read_u32(&d[8..]) as u64)
        };
        if lengths == (e.packed, e.size) && Le::read_u32(d) == e.crc {
            e.end = pos + len as u64;
            return Ok(true);
        }
    }
    Ok(false)
}
fn stored(f: &mut File, end: u64, e: &mut Entry, wide: bool) -> Result<bool> {
    let mut hash = zyl_codecs::crc32::Hasher::new();
    let mut pos = e.data;
    while let Some(at) = find(f, pos, end, DESCRIPTOR)? {
        f.seek(SeekFrom::Start(pos))?;
        let mut buf = [0; 32768];
        while pos < at {
            let n = (at - pos).min(buf.len() as u64) as usize;
            f.read_exact(&mut buf[..n])?;
            hash.update(&buf[..n]);
            pos += n as u64;
        }
        e.crc = hash.clone().finalize();
        e.size = at - e.data;
        e.packed = e.size;
        if descriptor(f, end, e, wide)? {
            return Ok(true);
        }
        hash.update(&DESCRIPTOR[..1]);
        pos += 1;
    }
    Ok(false)
}
fn measure(f: &mut File, limit: u64, method: u16) -> Result<Option<(u64, u64, u32)>> {
    let mut r = BufReader::new(f.take(limit));
    let mut hash = zyl_codecs::crc32::Hasher::new();
    let mut total = 0;
    let mut output = [0; 65536];
    let mut count = |input: &mut dyn Read| -> Result<bool> {
        loop {
            crate::control::checkpoint()?;
            let Ok(n) = input.read(&mut output) else {
                return Ok(false);
            };
            if n == 0 {
                return Ok(true);
            }
            total += n as u64;
            hash.update(&output[..n]);
        }
    };
    let valid = if method == 0 {
        count(&mut r)?
    } else {
        count(&mut crate::codecs::bufread::DeflateDecoder::new(&mut r))?
    };
    if !valid {
        return Ok(None);
    }
    let used = limit - r.get_ref().limit() - r.buffer().len() as u64;
    Ok(Some((used, total, hash.finalize())))
}
pub(super) fn parse(f: &mut File, at: u64, end: u64) -> Result<Option<Entry>> {
    if end - at < 30 {
        return Ok(None);
    }
    let mut h = [0; 30];
    f.seek(SeekFrom::Start(at))?;
    f.read_exact(&mut h)?;
    let flags = Le::read_u16(&h[6..]);
    let method = Le::read_u16(&h[8..]);
    let n = Le::read_u16(&h[26..]) as usize;
    let len = n + Le::read_u16(&h[28..]) as usize;
    let data = at + 30 + len as u64;
    if flags & !0x80e != 0 || !matches!(method, 0 | 8) || n == 0 || data > end {
        return Ok(None);
    }
    let mut meta = vec![0; len];
    f.read_exact(&mut meta)?;
    let Ok(name) = std::str::from_utf8(&meta[..n]) else {
        return Ok(None);
    };
    let path = name.strip_suffix('/').unwrap_or(name);
    if path.split('/').any(|c| crate::validate(c).is_err()) {
        return Ok(None);
    }
    let mut e = Entry {
        name: name.to_owned(),
        data,
        method,
        stamp: Le::read_u32(&h[10..]),
        crc: Le::read_u32(&h[14..]),
        packed: Le::read_u32(&h[18..]) as u64,
        size: Le::read_u32(&h[22..]) as u64,
        end: 0,
    };
    let wide = e.size == u32::MAX as u64 || e.packed == u32::MAX as u64;
    let desc = flags & 8 != 0;
    if wide && !desc && zip64(&meta[n..], &mut e.size, &mut e.packed).is_none() {
        return Ok(None);
    }
    if method == 0 && desc {
        if !stored(f, end, &mut e, wide)? {
            return Ok(None);
        }
    } else {
        let limit = if desc { end - data } else { e.packed };
        if limit > end - data {
            return Ok(None);
        }
        let Some(values) = measure(f, limit, method)? else {
            return Ok(None);
        };
        if desc {
            (e.packed, e.size, e.crc) = values;
            if !descriptor(f, end, &mut e, wide)? {
                return Ok(None);
            }
        } else {
            if values != (e.packed, e.size, e.crc) {
                return Ok(None);
            }
            e.end = data + e.packed;
        }
    }
    Ok((!name.ends_with('/') || e.size == 0).then_some(e))
}
