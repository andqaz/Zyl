//! Словарь и команды копирования RAR 5. Состояние переносится между
//! зависимыми записями Solid. Независимый файл можно фильтровать на месте.
use super::huffman::{Bits, Tables};

mod streaming;
use anyhow::{Context, Result, ensure};
#[derive(Default)]
pub(super) struct Decoder {
    /// Словарь не потребуется последующим записям архива.
    pub(super) standalone: bool,
    tables: Tables,
    offsets: [usize; 4],
    last: usize,
    history: Vec<u8>,
    filters: Vec<Filter>,
}
pub(super) struct Filter {
    pub(super) start: usize,
    pub(super) size: usize,
    rar4: bool,
    kind: usize,
    registers: [usize; 2],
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
            rar4: false,
            start,
            size,
            kind,
            registers: [channels, 0],
        })
    }
    pub(super) fn legacy(start: usize, size: usize, kind: usize, registers: [usize; 2]) -> Self {
        Self {
            rar4: true,
            start,
            size,
            kind,
            registers,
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
        if self.kind == 6 {
            return super::classic_transforms::itanium(dst, self.start);
        } else if self.kind == 5 {
            return super::classic_transforms::rgb(dst, self.registers);
        } else if self.kind == 4 {
            return super::audio::decode(dst, self.registers[0]);
        } else if self.kind == 0 {
            if self.registers[0] == 1 {
                let mut prev = 0u8;
                for byte in dst {
                    prev = prev.wrapping_sub(*byte);
                    *byte = prev;
                }
                return Ok(());
            }
            let src = dst.to_vec();
            let mut p = 0;
            for channel in 0..self.registers[0] {
                let mut prev = 0u8;
                for i in (channel..dst.len()).step_by(self.registers[0]) {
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
                // Не ищем команды внутри операнда и неполного хвоста.
                let scan = &dst[i..dst.len() - 4];
                let next = if self.kind == 2 {
                    memchr::memchr2(0xe8, 0xe9, scan)
                } else {
                    memchr::memchr(0xe8, scan)
                };
                let Some(skip) = next else { break };
                i += skip + 1;
                // RAR4 использует полный 32-битный адрес, RAR5 — младшие 24 бита.
                let address = (self.start + i) as u32;
                let offset = if self.rar4 {
                    address
                } else {
                    address & 0xffffff
                } as i32;
                let v = i32::from_le_bytes(dst[i..i + 4].try_into()?);
                let value = if v < 0 && v.wrapping_add(offset) >= 0 {
                    v + (1 << 24)
                } else if (0..1 << 24).contains(&v) {
                    v.wrapping_sub(offset)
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
    fn commands<const SMALL: bool>(
        &mut self,
        b: &mut Bits,
        out: &mut streaming::Cursor,
    ) -> Result<()> {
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
            let sym = if SMALL && end - self.history.len() >= 3 {
                let Some(sym) = self.tables.main.literals(b, &mut self.history)? else {
                    continue;
                };
                sym
            } else {
                self.tables.main.symbol(b)?
            };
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
        if self.standalone && size <= super::output::BATCH {
            self.history.try_reserve_exact(size)?;
        }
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
        let mut output = super::output::member_bytes(
            &mut self.history,
            start,
            start + size,
            self.standalone && size <= super::output::BATCH,
        );
        let mut last = 0;
        for f in &self.filters {
            ensure!(f.start >= last);
            f.apply(&mut output)?;
            last = f.start + f.size
        }
        Ok(output)
    }
}

#[cfg(test)]
mod address_tests {
    use super::Filter;

    #[test]
    fn x86_address_after_sixteen_mib() {
        let start = 1 << 24;
        let mut filter = Filter::legacy(start, 5, 1, [0; 2]);
        for (legacy, expected) in [(true, -16_777_217i32), (false, -1)] {
            filter.rar4 = legacy;
            let mut bytes = [0xe8, 0, 0, 0, 0];
            filter.apply_at(&mut bytes, start).unwrap();
            assert_eq!(bytes[1..], expected.to_le_bytes());
        }
    }
}

#[cfg(test)]
mod standard_filter_tests {
    use super::Filter;

    #[test]
    fn single_channel_wraps_in_place() {
        let mut data = [1, 255, 3, 4];
        Filter::legacy(0, data.len(), 0, [1, 0])
            .apply_at(&mut data, 0)
            .unwrap();
        assert_eq!(data, [255, 0, 253, 249]);
    }

    #[test]
    fn branch_search_skips_operands_and_incomplete_tail() {
        let mut data = [7, 0xe8, 0xe9, 0, 0, 0, 0xe9, 9, 0, 0, 0, 0xe8, 1, 2, 3];
        Filter::legacy(0, data.len(), 2, [0; 2])
            .apply_at(&mut data, 0)
            .unwrap();
        assert_eq!(
            data,
            [7, 0xe8, 0xe7, 0, 0, 0, 0xe9, 2, 0, 0, 0, 0xe8, 1, 2, 3]
        );
    }

    #[test]
    fn rar5_transforms() {
        for (kind, input, expected) in [
            (0, [1, 2, 3, 4, 5], [255, 252, 253, 247, 250]),
            (1, [232, 1, 0, 0, 0], [232, 0, 0, 0, 0]),
            (2, [233, 1, 0, 0, 0], [233, 0, 0, 0, 0]),
            (3, [3, 0, 0, 235, 1], [2, 0, 0, 235, 1]),
        ] {
            let mut data = input;
            let start = if kind == 3 { 4 } else { 0 };
            Filter {
                rar4: false,
                start,
                size: 5,
                kind,
                registers: [2, 0],
            }
            .apply_at(&mut data, start)
            .unwrap();
            assert_eq!(data, expected);
        }
    }
}
