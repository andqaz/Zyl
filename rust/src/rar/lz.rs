//! Словарь и команды копирования RAR 5. Состояние переносится между
//! зависимыми записями Solid. Преобразования применяются только к копии файла.
use super::huffman::{Bits, Tables};

mod streaming;
use anyhow::{Context, Result, ensure};
#[derive(Default)]
pub(super) struct Decoder {
    tables: Tables,
    offsets: [usize; 4],
    last: usize,
    history: Vec<u8>,
    filters: Vec<Filter>,
}
pub(super) struct Filter {
    pub(super) start: usize,
    pub(super) size: usize,
    kind: usize,
    channels: usize,
}
fn integer(b: &mut Bits) -> Result<usize> {
    let n = b.get(2)? + 1;
    let mut v = 0;
    for i in 0..n {
        v |= b.get(8)? << (8 * i)
    }
    Ok(v)
}
impl Filter {
    fn read(b: &mut Bits, pos: usize) -> Result<Self> {
        let start = pos + integer(b)?;
        let size = integer(b)?;
        let kind = b.get(3)?;
        let channels = if kind == 0 { b.get(5)? + 1 } else { 0 };
        ensure!(size <= 4 << 20 && kind <= 3, "unsupported RAR filter");
        Ok(Self {
            start,
            size,
            kind,
            channels,
        })
    }
    pub(super) fn legacy(start: usize, size: usize, kind: usize, channels: usize) -> Self {
        Self {
            start,
            size,
            kind,
            channels,
        }
    }
    pub(super) fn apply(&self, data: &mut [u8]) -> Result<()> {
        self.apply_at(data, 0)
    }
    pub(super) fn apply_at(&self, data: &mut [u8], base: usize) -> Result<()> {
        let at = self.start.checked_sub(base).context("RAR filter overlap")?;
        let dst = data
            .get_mut(at..at + self.size)
            .context("RAR filter range")?;
        if self.kind == 0 {
            let src = dst.to_vec();
            let mut p = 0;
            for channel in 0..self.channels {
                let mut prev = 0u8;
                for i in (channel..dst.len()).step_by(self.channels) {
                    prev = prev.wrapping_sub(src[p]);
                    dst[i] = prev;
                    p += 1
                }
            }
        } else if self.kind == 3 {
            for (i, v) in dst.as_chunks_mut::<4>().0.iter_mut().enumerate() {
                if v[3] == 0xeb {
                    let addr = u32::from_le_bytes(*v).wrapping_sub((self.start / 4 + i) as u32);
                    v[..3].copy_from_slice(&addr.to_le_bytes()[..3])
                }
            }
        } else {
            let mut i = 0;
            while i + 5 <= dst.len() {
                let op = dst[i];
                i += 1;
                if op != 0xe8 && (op != 0xe9 || self.kind != 2) {
                    continue;
                }
                let offset = ((self.start + i) & 0xffffff) as i32;
                let v = i32::from_le_bytes(dst[i..i + 4].try_into()?);
                let value = if v < 0 && v >= -offset {
                    v + (1 << 24)
                } else if (0..1 << 24).contains(&v) {
                    v - offset
                } else {
                    v
                };
                dst[i..i + 4].copy_from_slice(&value.to_le_bytes());
                i += 4;
            }
        }
        Ok(())
    }
}
fn length(slot: usize, b: &mut Bits) -> Result<usize> {
    if slot < 8 {
        return Ok(slot + 2);
    }
    let n = slot / 4 - 1;
    Ok(((4 + slot % 4) << n) + 2 + b.get(n)?)
}
fn length_bytes(flags: u8) -> Result<usize> {
    let n = ((flags >> 3) & 3) as usize + 1;
    ensure!(n <= 3 && flags & 32 == 0, "invalid RAR block flags");
    Ok(n)
}
fn block_length(header: &[u8]) -> Result<usize> {
    let mut length = 0;
    let mut check = 0x5a ^ header[0];
    for (i, &v) in header[2..].iter().enumerate() {
        length |= (v as usize) << (8 * i);
        check ^= v;
    }
    ensure!(
        header[1] == check && length != 0,
        "invalid RAR block length"
    );
    Ok(length)
}
impl Decoder {
    fn distance(&self, b: &mut Bits) -> Result<usize> {
        let sym = self.tables.distance.symbol(b)?;
        if sym < 4 {
            return Ok(sym + 1);
        }
        let n = sym / 2 - 1;
        let tail = if n >= 4 {
            (b.get(n - 4)? << 4) + self.tables.low.symbol(b)?
        } else {
            b.get(n)?
        };
        Ok(((2 + (sym & 1)) << n) + tail + 1)
    }
    fn commands(&mut self, b: &mut Bits, out: &mut streaming::Cursor) -> Result<()> {
        if self.tables.main.identity()
            && let Some(bytes) = b.aligned_tail()
        {
            ensure!(bytes.len() <= out.size - out.sent - (self.history.len() - out.start));
            for chunk in bytes.chunks(super::output::BATCH) {
                self.history.extend_from_slice(chunk);
                if self.history.len() >= out.threshold {
                    self.emit(out, false)?;
                }
            }
            return Ok(());
        }
        let window = out.window;
        while b.more() {
            if self.history.len() >= out.threshold {
                self.emit(out, false)?;
            }
            let end = out.start + (out.size - out.sent);
            let sym = self.tables.main.symbol(b)?;
            let pos = self.history.len();
            let (dist, n) = match sym {
                0..=255 => {
                    ensure!(pos < end);
                    self.history.push(sym as u8);
                    continue;
                }
                256 => {
                    ensure!(self.filters.len() < 8192);
                    let filter = Filter::read(b, out.sent + (pos - out.start))?;
                    ensure!(
                        filter.start + filter.size <= out.size
                            && self
                                .filters
                                .last()
                                .is_none_or(|f| f.start + f.size <= filter.start),
                        "invalid RAR filter range"
                    );
                    self.filters.push(filter);
                    continue;
                }
                257 => (self.offsets[0], self.last),
                258..=261 => {
                    self.offsets[..=sym - 258].rotate_right(1);
                    (self.offsets[0], length(self.tables.repeat.symbol(b)?, b)?)
                }
                _ => {
                    let n = length(sym - 262, b)?;
                    let d = self.distance(b)?;
                    self.offsets.rotate_right(1);
                    self.offsets[0] = d;
                    (
                        d,
                        n + usize::from(d > 0x100)
                            + usize::from(d > 0x2000)
                            + usize::from(d > 0x40000),
                    )
                }
            };
            ensure!(
                n != 0 && dist > 0 && dist <= pos && dist <= window && n <= end - pos,
                "RAR match outside window"
            );
            self.last = n;
            if dist == 1 {
                self.history.resize(pos + n, self.history[pos - 1]);
                continue;
            }
            let mut left = n;
            let from = pos - dist;
            while left != 0 {
                let next = left.min(self.history.len() - from);
                self.history.extend_from_within(from..from + next);
                left -= next
            }
        }
        Ok(())
    }
    // Обычная и потоковая записи Solid используют один словарь, таблицы
    // и историю расстояний. Фильтры, напротив, принадлежат отдельному файлу.
    fn begin_member(&mut self, window: usize, solid: bool) {
        if !solid {
            self.history.clear();
            self.tables = Default::default();
            self.offsets = [0; 4];
            self.last = 0
        }
        if self.history.len() > window {
            let drop = self.history.len() - window;
            self.history.copy_within(drop.., 0);
            self.history.truncate(window)
        }
        self.filters.clear();
    }

    pub fn decode(
        &mut self,
        mut src: &[u8],
        size: usize,
        window: usize,
        solid: bool,
        stored: bool,
        padded: bool,
    ) -> Result<Vec<u8>> {
        self.begin_member(window, solid);
        let start = self.history.len();
        if stored {
            ensure!(src.len() == size);
            self.history.extend_from_slice(src)
        } else {
            let mut out = streaming::Cursor::new(size, window, start, None);
            loop {
                crate::control::checkpoint()?;
                ensure!(src.len() >= 3);
                let flags = src[0];
                let n = length_bytes(flags)?;
                ensure!(src.len() >= n + 2);
                let block = block_length(&src[..n + 2])?;
                ensure!(block <= src.len() - n - 2);
                self.block(flags, &src[n + 2..n + 2 + block], &mut out)?;
                src = &src[n + 2 + block..];
                if flags & 64 != 0 {
                    ensure!(src.is_empty() || padded && src.len() < 16);
                    break;
                }
            }
        }
        ensure!(
            self.history.len() - start == size,
            "invalid RAR decoded size"
        );
        let mut output = self.history[start..].to_vec();
        let mut last = 0;
        for f in &self.filters {
            ensure!(f.start >= last);
            f.apply(&mut output)?;
            last = f.start + f.size
        }
        Ok(output)
    }
}
