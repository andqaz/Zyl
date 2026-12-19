//! Прямое чтение полей Brotli младшими битами вперёд. Предпросмотр
//! дополняется нулями, фактическое потребление всегда проверяет границу.
use super::invalid;
use std::io::Result;
pub(super) struct Bits<'a> {
    pub data: &'a [u8],
    pub pos: usize,
}
impl<'a> Bits<'a> {
    pub fn peek(&self, n: usize) -> usize {
        let tail = &self.data[self.pos / 8..];
        let x = if let Some(v) = tail.first_chunk() {
            u32::from_le_bytes(*v)
        } else {
            let mut buf = [0; 4];
            buf[..tail.len()].copy_from_slice(tail);
            u32::from_le_bytes(buf)
        };
        (x as usize >> (self.pos & 7)) & ((1 << n) - 1)
    }
    pub fn skip(&mut self, n: usize) -> Result<()> {
        if self.pos + n > self.data.len() * 8 {
            return Err(invalid());
        }
        self.pos += n;
        Ok(())
    }
    pub fn get(&mut self, n: usize) -> Result<usize> {
        let v = self.peek(n);
        self.skip(n)?;
        Ok(v)
    }
    pub fn align(&mut self) -> Result<()> {
        if self.get((8 - self.pos % 8) % 8)? != 0 {
            return Err(invalid());
        }
        Ok(())
    }
    pub fn raw(&mut self, n: usize) -> Result<&'a [u8]> {
        self.align()?;
        let index = self.pos / 8;
        self.skip(n * 8)?;
        Ok(&self.data[index..index + n])
    }
    pub fn count(&mut self) -> Result<usize> {
        if self.get(1)? == 0 {
            return Ok(1);
        }
        let n = self.get(3)?;
        Ok(1 + (1 << n) + self.get(n)?)
    }
}
