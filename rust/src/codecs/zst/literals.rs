//! Секции литералов Zstandard. Поддерживает прямые и сжатые веса,
//! повторную таблицу и один или четыре обратных потока.
use super::{BLOCK, bits::*, fse::Table, invalid};
use std::io;
#[derive(Default)]
pub(super) struct Tree {
    log: usize,
    codes: Vec<(u8, usize)>,
}
impl Tree {
    fn parse(&mut self, data: &mut &[u8]) -> io::Result<()> {
        let hd = field(data, 1)?;
        let mut w = if hd >= 128 {
            let n = hd - 127;
            take(data, n.div_ceil(2))?
                .iter()
                .flat_map(|v| [v >> 4, v & 15])
                .take(n)
                .collect::<Vec<_>>()
        } else {
            Table::weights(&mut take(data, hd)?)?
        };
        if w.len() > 255 || w.iter().any(|&x| x > 11) {
            return Err(invalid());
        }
        let sum: usize = w.iter().map(|&v| (1usize << v) >> 1).sum();
        if sum == 0 || sum >= 2048 {
            return Err(invalid());
        }
        self.log = sum.ilog2() as usize + 1;
        let missing = (1 << self.log) - sum;
        if !missing.is_power_of_two() {
            return Err(invalid());
        }
        w.push(missing.ilog2() as u8 + 1);
        self.codes.clear();
        for weight in 1..=self.log {
            for (i, &v) in w.iter().enumerate() {
                if v as usize == weight {
                    self.codes.resize(
                        self.codes.len() + (1 << (weight - 1)),
                        (i as u8, self.log + 1 - weight),
                    )
                }
            }
        }
        if self.codes.len() != 1 << self.log {
            return Err(invalid());
        }
        Ok(())
    }
    fn decode(&self, src: &[u8], out: &mut [u8]) -> io::Result<()> {
        if self.codes.is_empty() {
            return Err(invalid());
        }
        let mut r = Reverse::new(src)?;
        for v in out {
            let (sym, n) = self.codes[r.peek(self.log)];
            r.left = r.left.checked_sub(n).ok_or_else(invalid)?;
            *v = sym
        }
        if r.left != 0 {
            return Err(invalid());
        }
        Ok(())
    }
    pub fn section(&mut self, src: &mut &[u8], out: &mut Vec<u8>) -> io::Result<()> {
        let first = *src.first().ok_or_else(invalid)?;
        let kind = first & 3;
        let fmt = (first >> 2) & 3;
        out.clear();
        if kind <= 1 {
            let size = match fmt {
                0 | 2 => field(src, 1)? >> 3,
                1 => field(src, 2)? >> 4,
                _ => field(src, 3)? >> 4,
            };
            if size > BLOCK {
                return Err(invalid());
            }
            if kind == 0 {
                out.extend_from_slice(take(src, size)?)
            } else {
                out.resize(size, field(src, 1)? as u8)
            }
            return Ok(());
        }
        let bits = match fmt {
            0 | 1 => 10,
            2 => 14,
            _ => 18,
        };
        let h = field(src, (bits * 2 + 4) / 8)? >> 4;
        let size = h & ((1 << bits) - 1);
        let mut data = take(src, h >> bits)?;
        if size > BLOCK {
            return Err(invalid());
        }
        if kind == 2 {
            self.parse(&mut data)?
        }
        out.resize(size, 0);
        if fmt == 0 {
            return self.decode(data, out);
        }
        let step = size.div_ceil(4);
        if step * 3 > size {
            return Err(invalid());
        }
        let lengths = [
            field(&mut data, 2)?,
            field(&mut data, 2)?,
            field(&mut data, 2)?,
        ];
        if self.codes.is_empty() {
            return Err(invalid());
        }
        let mut streams = [
            Reverse::new(take(&mut data, lengths[0])?)?,
            Reverse::new(take(&mut data, lengths[1])?)?,
            Reverse::new(take(&mut data, lengths[2])?)?,
            Reverse::new(data)?,
        ];
        // Четыре независимые позиции чтения позволяют процессору параллельно
        // выбирать коды без зависимости от длины предыдущего символа другой полосы.
        let common = size - 3 * step;
        for i in 0..step {
            for (lane, r) in streams.iter_mut().enumerate() {
                if lane == 3 && i >= common {
                    break;
                }
                let (sym, n) = self.codes[r.peek(self.log)];
                r.left = r.left.checked_sub(n).ok_or_else(invalid)?;
                out[lane * step + i] = sym;
            }
        }
        if streams.iter().any(|r| r.left != 0) {
            return Err(invalid());
        }
        Ok(())
    }
}
