//! Арифметическое кодирование PPMd7. Оба направления используют одно
//! дерево контекстов и одинаково обновляют частоты после каждого символа.
use super::{Model, Range};
use anyhow::{Result, ensure};
use std::io::{Read, Write};

pub(super) trait Coding {
    fn binary(&self, byte: u8, p: u32) -> Result<bool>;
    fn count(&self, total: u32) -> Result<u32>;
    fn selected(&self, byte: u8, count: u32, end: u32) -> bool;
    fn interval(&mut self, total: u32, start: u32, size: u32) -> Result<()>;
    fn miss(&mut self, p: u32) -> Result<()>;
}
pub(super) struct Decode<'a, F>(pub &'a mut Range, pub &'a mut F);
impl<F: FnMut() -> Result<u8>> Coding for Decode<'_, F> {
    fn binary(&self, _: u8, p: u32) -> Result<bool> {
        self.0.binary(p)
    }
    fn count(&self, total: u32) -> Result<u32> {
        self.0.count(total)
    }
    fn selected(&self, _: u8, count: u32, end: u32) -> bool {
        count < end
    }
    fn interval(&mut self, total: u32, start: u32, size: u32) -> Result<()> {
        self.0.select(self.1, total, start, size)
    }
    fn miss(&mut self, p: u32) -> Result<()> {
        self.0.miss(self.1, p)
    }
}
struct Encoder<W> {
    out: W,
    symbol: u8,
    low: u64,
    width: u32,
    pending: u64,
    cached: u8,
}
impl<W: Write> Encoder<W> {
    // Откладываем цепочку 0xff, пока следующий интервал не определит перенос.
    fn shift(&mut self) -> Result<()> {
        let carry = (self.low >> 32) as u8;
        let low = self.low as u32;
        if low < 0xff00_0000 || carry != 0 {
            self.out.write_all(&[self.cached.wrapping_add(carry)])?;
            for _ in 1..self.pending {
                self.out.write_all(&[0xffu8.wrapping_add(carry)])?
            }
            self.pending = 0;
            self.cached = (low >> 24) as u8;
        }
        self.pending += 1;
        self.low = u64::from(low << 8);
        Ok(())
    }
    fn normalize(&mut self) -> Result<()> {
        ensure!(self.width != 0, "empty PPMd interval");
        while self.width < 1 << 24 {
            self.width <<= 8;
            self.shift()?
        }
        Ok(())
    }
}
impl<W: Write> Coding for Encoder<W> {
    fn binary(&self, byte: u8, _: u32) -> Result<bool> {
        Ok(self.symbol == byte)
    }
    fn count(&self, _: u32) -> Result<u32> {
        Ok(0)
    }
    fn selected(&self, byte: u8, _: u32, _: u32) -> bool {
        self.symbol == byte
    }
    fn interval(&mut self, total: u32, start: u32, size: u32) -> Result<()> {
        let step = self.width / total;
        self.low += u64::from(step * start);
        self.width = step * size;
        self.normalize()
    }
    fn miss(&mut self, p: u32) -> Result<()> {
        let lower = (self.width >> 14) * p;
        self.low += u64::from(lower);
        self.width -= lower;
        self.normalize()
    }
}

/// Кодирует один блок 7z без маркера конца, возвращает исходный размер.
/// При сбое чтения или записи вызывающий отбрасывает незаконченный поток.
pub fn encode(
    mut input: impl Read,
    output: impl Write,
    order: usize,
    memory: usize,
) -> Result<u64> {
    let mut model = Model::checked(order, memory)?;
    let mut encoder = Encoder {
        out: std::io::BufWriter::new(output),
        symbol: 0,
        low: 0,
        width: u32::MAX,
        pending: 1,
        cached: 0,
    };
    let mut total = 0;
    let mut buf = [0; 16384];
    loop {
        let n = input.read(&mut buf)?;
        if n == 0 {
            break;
        }
        for &value in &buf[..n] {
            encoder.symbol = value;
            model.process(&mut encoder)?;
        }
        total += n as u64;
    }
    for _ in 0..5 {
        encoder.shift()?
    }
    encoder.out.flush()?;
    Ok(total)
}
