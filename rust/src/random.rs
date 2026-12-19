//! Произвольный доступ проверяет индекс, использованные кадры и их опорные блоки.
//! Для проверки остальных данных архива предназначена команда test.
use crate::{
    MAGIC,
    blocks::{BLOCK, decode, inflate},
    dense::var,
    index::LIMIT,
};
use anyhow::{Context, Result, ensure};
use byteorder::{ByteOrder, LittleEndian as Le, ReadBytesExt};
use sha2_fast::{Digest, Sha256};
use std::{
    fs::File,
    io::{self, Read, Seek, SeekFrom, Write},
    path::Path,
};
fn lookup(mut data: &[u8], key: &str, count: usize) -> Result<u64> {
    let pages = count.div_ceil(64) * 4;
    ensure!(pages <= data.len());
    let (offsets, paths) = data.split_at(pages);
    data = paths;
    let mut name: Vec<u8> = vec![];
    let mut at = 0u64;
    for i in 0..count {
        if i % 64 == 0 {
            ensure!(Le::read_u32(&offsets[i / 64 * 4..]) as usize == paths.len() - data.len());
            name.clear();
            at = 0;
        }
        let common = usize::try_from(var(&mut data)?)?;
        let len = usize::try_from(var(&mut data)?)?;
        ensure!(common <= name.len() && len <= data.len() && common + len <= 65535);
        name.truncate(common);
        name.extend(&data[..len]);
        data = &data[len..];
        at = at.checked_add(var(&mut data)?).context("offset overflow")?;
        if name == key.as_bytes() {
            return Ok(at);
        }
    }
    Err(io::Error::new(io::ErrorKind::NotFound, "file not found").into())
}
fn locate(mut data: &[u8], key: &str) -> Result<u64> {
    let raw = if data.starts_with(&[0; 4]) {
        data = &data[4..];
        data.read_u32::<Le>()? as usize
    } else {
        0
    };
    let frames = data.read_u32::<Le>()? as usize;
    ensure!(frames <= data.len() / 41 && raw <= LIMIT);
    data = &data[frames * 41..];
    let count = data.read_u32::<Le>()? as usize;
    if raw == 0 {
        return lookup(data, key, count);
    }
    let pages = count.div_ceil(64) * 4;
    ensure!(pages <= data.len());
    let mut out = data[..pages].to_owned();
    data = &data[pages..];
    while !data.is_empty() {
        let n = data.read_u32::<Le>()? as usize;
        let m = data.read_u32::<Le>()? as usize;
        ensure!(m > 0 && m <= n && n <= 65536 && m <= data.len() && out.len() + n <= raw + pages);
        if n == m {
            out.extend(&data[..m])
        } else {
            out.extend(inflate(&data[..m], n)?)
        }
        data = &data[m..]
    }
    ensure!(out.len() == raw + pages);
    lookup(&out, key, count)
}
pub(crate) struct Indexed<R> {
    input: R,
    table: Vec<u8>,
    offsets: Vec<u64>,
    pub(crate) pos: u64,
    block: usize,
    buf: Vec<u8>,
    history: Vec<u8>,
    group: usize,
    wide: bool,
}
impl<R: Read + Seek> Indexed<R> {
    fn load(&mut self, i: usize) -> Result<Vec<u8>> {
        let offset = *self.offsets.get(i).context("outside stream")?;
        let row = &self.table[i * 41..][..41];
        let mut h = [0; 9];
        self.input.seek(SeekFrom::Start(offset))?;
        self.input.read_exact(&mut h)?;
        ensure!(row[..9] == h);
        let mut data = vec![0; Le::read_u32(&h[4..]) as usize];
        self.input.read_exact(&mut data)?;
        ensure!(Sha256::digest(&data)[..] == row[9..], "frame SHA-256");
        if h[8] == 6 {
            // Догружаем только префикс текущей группы. Рекурсивной цепочки
            // ссылок нет, каждый предшествующий кадр проверяется один раз.
            let first = i - i % crate::blocks::GROUP;
            ensure!(first != i);
            if self.group != first || self.history.len() > (i - first) * BLOCK {
                self.history.clear();
                self.group = first;
            }
            while self.history.len() < (i - first) * BLOCK {
                let j = first + self.history.len() / BLOCK;
                let prior = self.load(j)?;
                ensure!(prior.len() == BLOCK);
                self.history.extend_from_slice(&prior);
            }
            return decode(6, &data, Le::read_u32(&h) as usize, &self.history);
        }
        let base = if h[8] == 4 {
            ensure!(!i.is_multiple_of(8));
            self.load(i - i % 8)?
        } else {
            vec![]
        };
        decode(h[8], &data, Le::read_u32(&h) as usize, &base)
    }
}
impl<R: Read + Seek> Read for Indexed<R> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        let i = (self.pos / BLOCK as u64) as usize;
        if self.block != i {
            self.buf = self.load(i).map_err(io::Error::other)?;
            if self.wide && i.is_multiple_of(crate::blocks::GROUP) {
                self.history.clear();
                self.group = i;
            }
            if self.group != usize::MAX
                && self.history.len() < crate::blocks::GROUP * BLOCK
                && i == self.group + self.history.len() / BLOCK
                && self.buf.len() == BLOCK
            {
                self.history.extend_from_slice(&self.buf);
            }
            self.block = i
        }
        let at = (self.pos % BLOCK as u64) as usize;
        if at >= self.buf.len() {
            return Ok(0);
        }
        let n = b.len().min(self.buf.len() - at);
        b[..n].copy_from_slice(&self.buf[at..at + n]);
        self.pos += n as u64;
        Ok(n)
    }
}
/// Передаёт в выходной поток файл или диапазон. Ошибка чтения может оставить неполный вывод.
pub fn cat(path: &Path, key: &str, range: Option<(u64, u64)>, out: &mut dyn Write) -> Result<()> {
    cat_with_password(path, key, range, out, None)
}
/// Проверяет тег длины и расшифровывает только фрагменты запрошенного диапазона.
pub fn cat_with_password(
    path: &Path,
    key: &str,
    range: Option<(u64, u64)>,
    out: &mut dyn Write,
    password: Option<&[u8]>,
) -> Result<()> {
    let input: Box<dyn crate::seal::Source> = if path.extension().is_some_and(|s| s == "001") {
        Box::new(crate::volumes::Series::open(path)?)
    } else {
        Box::new(File::open(path)?)
    };
    let input = if let Some(pw) = password {
        crate::seal::open(input, pw)?
    } else {
        input
    };
    read(input, key, range, out)
}
fn read(
    f: impl Read + Seek,
    key: &str,
    range: Option<(u64, u64)>,
    out: &mut dyn Write,
) -> Result<()> {
    let (mut r, v) = open(f, Some(key))?;
    ensure!(matches!(r.read_u8()?, 1 | 10));
    let total = r.read_u64::<Le>()?;
    r.read_i64::<Le>()?;
    r.read_u16::<Le>()?;
    let len = r.read_u16::<Le>()? as usize;
    if v >= 11 {
        r.read_u32::<Le>()?;
    }
    let mut name = vec![0; len];
    r.read_exact(&mut name)?;
    ensure!(key.rsplit('/').next().is_some_and(|k| k.as_bytes() == name));
    let runs = crate::unpack::metadata(&mut r, v, total, false)?;
    let (begin, length) = range.unwrap_or((0, total));
    ensure!(total <= 1 << 44 && begin <= total && length <= total - begin);
    let end = begin + length;
    let mut cursor = begin;
    for (at, n) in runs {
        let lo = begin.max(at);
        let hi = end.min(at + n);
        if lo < hi {
            io::copy(&mut io::repeat(0).take(lo - cursor), out)?;
            let next = r.pos.checked_add(n).context("overflow")?;
            r.pos += lo - at;
            ensure!(io::copy(&mut (&mut r).take(hi - lo), out)? == hi - lo);
            r.pos = next;
            cursor = hi
        } else {
            r.pos = r.pos.checked_add(n).context("overflow")?
        }
    }
    io::copy(&mut io::repeat(0).take(end - cursor), out)?;
    Ok(())
}

pub(crate) fn open<R: Read + Seek>(mut f: R, key: Option<&str>) -> Result<(Indexed<R>, u8)> {
    let mut magic = [0; 8];
    f.read_exact(&mut magic)?;
    let v = magic[5];
    magic[5] = MAGIC[5];
    ensure!(
        &magic == MAGIC && matches!(v, 4 | 8 | 11 | 12 | crate::blocks::WIDE),
        "expected indexed ZYL"
    );
    let end = f.seek(SeekFrom::End(-72))?;
    let size = f.read_u64::<Le>()?;
    ensure!(size <= LIMIT as u64 && size >= 8 && end >= size + 17);
    let mut sum = [0; 32];
    f.read_exact(&mut sum)?;
    f.seek(SeekFrom::Start(end - size))?;
    let mut b = vec![0; size as usize + 8];
    f.read_exact(&mut b)?;
    ensure!(Sha256::digest(&b)[..] == sum, "index SHA-256");
    let bytes = &b[..size as usize];
    let pos = match key {
        Some(key) => locate(bytes, key)?,
        None => {
            ensure!(v == 12 || v == crate::blocks::WIDE);
            0
        }
    };
    let head = if bytes.starts_with(&[0; 4]) { 8 } else { 0 };
    ensure!(head + 4 <= bytes.len());
    let n = Le::read_u32(&bytes[head..]) as usize;
    ensure!(n <= (bytes.len() - head - 4) / 41);
    let table = &bytes[head + 4..][..n * 41];
    let mut offsets = Vec::with_capacity(n);
    let mut start = 8u64;
    for (i, row) in table.as_chunks::<41>().0.iter().enumerate() {
        let raw = Le::read_u32(row) as usize;
        let stored = Le::read_u32(&row[4..]) as usize;
        ensure!(stored > 0 && stored <= raw && raw <= BLOCK && (raw == BLOCK || i + 1 == n));
        ensure!(if v == crate::blocks::WIDE {
            row[8] != 4
        } else {
            row[8] != 6
        });
        offsets.push(start);
        start += 9 + stored as u64
    }
    ensure!(start + 9 == end - size);
    let r = Indexed {
        input: f,
        table: table.to_vec(),
        offsets,
        pos,
        block: usize::MAX,
        buf: vec![],
        history: vec![],
        group: usize::MAX,
        wide: v == crate::blocks::WIDE,
    };
    Ok((r, v))
}
