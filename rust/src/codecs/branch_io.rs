//! Буферизация фильтров BCJ для 7z и XZ. Граница вызова Read или Write
//! может проходить внутри инструкции, поэтому её хвост остаётся в фильтре.
use super::branch::Arch;
use std::io::{self, Read, Write};

/// Запись относительных переходов в виде абсолютных адресов.
pub struct Writer<W> {
    pub(crate) inner: W,
    pub(crate) arch: Option<Arch>,
    address: u32,
    mask: u32,
    pending: Vec<u8>,
}
impl<W: Write> Writer<W> {
    /// Начинает новый блок с нулевого адреса.
    pub fn new(inner: W, arch: Arch) -> Self {
        Self::plain(inner, Some(arch))
    }
    pub(crate) fn plain(inner: W, arch: Option<Arch>) -> Self {
        Self {
            inner,
            arch,
            address: 0,
            mask: 0,
            pending: Vec::new(),
        }
    }
    /// Передаёт неизменённый хвост и возвращает кодер следующего слоя.
    pub fn finish(mut self) -> io::Result<W> {
        self.inner.write_all(&self.pending)?;
        Ok(self.inner)
    }
}
impl<W: Write> Write for Writer<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        let Some(arch) = self.arch else {
            return self.inner.write(b);
        };
        let n = b.len().min(65536);
        self.pending.extend_from_slice(&b[..n]);
        let ready = arch.convert(&mut self.pending, self.address, true, &mut self.mask);
        self.inner.write_all(&self.pending[..ready])?;
        self.pending.drain(..ready);
        self.address = self.address.wrapping_add(ready as u32);
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        self.inner.flush()
    }
}
/// Потоковый фильтр. Передаёт хвост последней неполной команды без изменения.
pub struct Stream<R> {
    pub(crate) inner: R,
    arch: Arch,
    address: u32,
    encode: bool,
    mask: u32,
    data: Vec<u8>,
    start: usize,
    end: usize,
    used: usize,
}
impl<R: Read> Stream<R> {
    /// Создаёт поток с заданной начальной позицией и направлением.
    pub fn new(inner: R, arch: Arch, address: u32, encode: bool) -> Self {
        Self {
            inner,
            arch,
            address,
            encode,
            mask: 0,
            data: vec![0; 65536],
            start: 0,
            end: 0,
            used: 0,
        }
    }
}
impl<R: Read> Read for Stream<R> {
    fn read(&mut self, out: &mut [u8]) -> io::Result<usize> {
        if out.is_empty() {
            return Ok(0);
        }
        while self.start == self.end {
            self.data.copy_within(self.end..self.used, 0);
            self.used -= self.end;
            self.start = 0;
            self.end = 0;
            let n = self.inner.read(&mut self.data[self.used..])?;
            self.used += n;
            if n == 0 {
                self.end = self.used;
                break;
            }
            self.end = self.arch.convert(
                &mut self.data[..self.used],
                self.address,
                self.encode,
                &mut self.mask,
            );
            self.address = self.address.wrapping_add(self.end as u32);
        }
        let n = out.len().min(self.end - self.start);
        out[..n].copy_from_slice(&self.data[self.start..self.start + n]);
        self.start += n;
        Ok(n)
    }
}
