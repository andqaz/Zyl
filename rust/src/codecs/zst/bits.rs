//! Чтение полей Zstandard. Таблицы хранятся в прямом порядке, а коды
//! символов и дополнительные биты читаются с конца полезного потока.
use super::invalid;
use std::io;
pub(super) fn take<'a>(src: &mut &'a [u8], n: usize) -> io::Result<&'a [u8]> {
    let (data, tail) = src.split_at_checked(n).ok_or_else(invalid)?;
    *src = tail;
    Ok(data)
}
#[inline]
pub(super) fn little(src: &[u8]) -> u64 {
    if let Some(word) = src.first_chunk() {
        return u64::from_le_bytes(*word);
    }
    let mut b = [0; 8];
    let n = src.len().min(8);
    b[..n].copy_from_slice(&src[..n]);
    u64::from_le_bytes(b)
}
pub(super) fn field(src: &mut &[u8], n: usize) -> io::Result<usize> {
    Ok(little(take(src, n)?) as usize)
}
pub(super) struct Reverse<'a> {
    bytes: &'a [u8],
    pub left: usize,
}
impl<'a> Reverse<'a> {
    pub fn new(bytes: &'a [u8]) -> io::Result<Self> {
        let end = *bytes.last().ok_or_else(invalid)?;
        if end == 0 {
            return Err(invalid());
        }
        Ok(Self {
            bytes,
            left: 8 * (bytes.len() - 1) + end.ilog2() as usize,
        })
    }
    pub fn peek(&self, n: usize) -> usize {
        let start = self.left.saturating_sub(n);
        let v = little(&self.bytes[start / 8..]) >> (start % 8);
        ((v as usize) << n.saturating_sub(self.left)) & ((1usize << n) - 1)
    }
    pub fn read(&mut self, n: usize) -> io::Result<usize> {
        if n == 0 {
            return Ok(0);
        }
        let result = self.peek(n);
        self.left = self.left.checked_sub(n).ok_or_else(invalid)?;
        Ok(result)
    }
}
pub(super) struct Forward<'a> {
    pub bytes: &'a [u8],
    pub pos: usize,
}
impl Forward<'_> {
    pub fn read(&mut self, n: usize) -> io::Result<usize> {
        if self.pos + n > self.bytes.len() * 8 {
            return Err(invalid());
        }
        let v = little(&self.bytes[self.pos / 8..]) >> (self.pos % 8);
        self.pos += n;
        Ok(v as usize & ((1 << n) - 1))
    }
}
