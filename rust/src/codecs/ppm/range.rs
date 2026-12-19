//! Арифметический декодер PPMd-H для RAR. Читает тот же поток битов, что
//! и LZ, чтобы после управляющего символа продолжить разбор без упреждения.

use anyhow::{Result, ensure};

/// Интервал RAR или 7z. Форматы используют разную нормализацию.
pub struct Range {
    seven: bool,
    low: u32,
    width: u32,
    code: u32,
}
impl Range {
    /// Принимает первые четыре байта диапазона RAR в сетевом порядке.
    pub fn rar(code: u32) -> Result<Self> {
        ensure!(code != u32::MAX);
        Ok(Self {
            seven: false,
            low: 0,
            width: u32::MAX,
            code,
        })
    }
    pub(super) fn finished(&self) -> bool {
        self.code == 0
    }
    pub(super) fn seven(code: u32) -> Result<Self> {
        Ok(Self {
            seven: true,
            ..Self::rar(code)?
        })
    }
    pub(super) fn binary(&self, threshold: u32) -> Result<bool> {
        if self.seven {
            Ok(self.code < (self.width >> 14) * threshold)
        } else {
            Ok(self.count(16384)? < threshold)
        }
    }
    pub(super) fn count(&self, total: u32) -> Result<u32> {
        ensure!(total > 0 && self.width >= total, "invalid PPM interval");
        let v = self.code / (self.width / total);
        ensure!(v < total, "PPM symbol outside interval");
        Ok(v)
    }
    pub(super) fn select(
        &mut self,
        b: &mut impl FnMut() -> Result<u8>,
        total: u32,
        start: u32,
        size: u32,
    ) -> Result<()> {
        let step = self.width / total;
        let base = start * step;
        self.code = self
            .code
            .checked_sub(base)
            .ok_or_else(|| anyhow::anyhow!("invalid PPM range"))?;
        self.low = self.low.wrapping_add(base);
        self.width = step * size;
        self.normalize(b)
    }
    // Только у двоичного разбиения 7z остаток деления принадлежит верхней
    // части. Обычная сумма частот тоже может равняться 16384.
    pub(super) fn miss(
        &mut self,
        b: &mut impl FnMut() -> Result<u8>,
        threshold: u32,
    ) -> Result<()> {
        if !self.seven {
            return self.select(b, 16384, threshold, 16384 - threshold);
        }
        let base = (self.width >> 14) * threshold;
        ensure!(self.code >= base);
        self.code -= base;
        self.width -= base;
        self.normalize(b)
    }
    fn normalize(&mut self, b: &mut impl FnMut() -> Result<u8>) -> Result<()> {
        ensure!(self.code < self.width);
        loop {
            if self.seven {
                if self.width >= 1 << 24 {
                    break;
                }
            } else if self.low ^ self.low.wrapping_add(self.width) >= 1 << 24 {
                if self.width >= 1 << 15 {
                    break;
                }
                self.width = self.low.wrapping_neg() & 32767;
            }
            self.code = (self.code << 8) | u32::from(b()?);
            self.width <<= 8;
            self.low <<= 8;
        }
        Ok(())
    }
}
