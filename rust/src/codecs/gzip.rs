//! Секции GZIP поверх DEFLATE. Проверяет FHCRC, CRC32 и ISIZE каждой секции.
use crate::crc32::Hasher;
use crate::{Compression, bufread::DeflateDecoder, write::DeflateEncoder};
use std::io::{self, BufRead, Read, Write};
fn invalid() -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, "invalid GZIP")
}
/// Разбирает заголовок одной секции и оставляет ввод на первом байте DEFLATE.
pub(crate) fn header(input: &mut impl BufRead) -> io::Result<()> {
    let mut fixed = [0; 10];
    input.read_exact(&mut fixed)?;
    let flags = fixed[3];
    if fixed[..3] != [31, 139, 8] || flags & 0xe0 != 0 {
        return Err(invalid());
    }
    let mut hash = Hasher::new();
    hash.update(&fixed);
    if flags & 4 != 0 {
        let mut len = [0; 2];
        input.read_exact(&mut len)?;
        hash.update(&len);
        let mut extra = vec![0; u16::from_le_bytes(len) as usize];
        input.read_exact(&mut extra)?;
        hash.update(&extra);
    }
    for bit in [8, 16] {
        if flags & bit != 0 {
            let mut s = Vec::new();
            input.by_ref().take(1 << 20).read_until(0, &mut s)?;
            if s.last() != Some(&0) {
                return Err(invalid());
            }
            hash.update(&s);
        }
    }
    if flags & 2 != 0 {
        let mut sum = [0; 2];
        input.read_exact(&mut sum)?;
        if hash.finalize() as u16 != u16::from_le_bytes(sum) {
            return Err(invalid());
        }
    }
    Ok(())
}

/// Декодирует сцепленные секции без чтения архива целиком.
pub struct Gzip<R> {
    reader: Option<R>,
    decoder: Option<DeflateDecoder<R>>,
    size: u32,
    hash: Hasher,
    seen: bool,
}
impl<R: BufRead> Gzip<R> {
    /// Проверка заголовка отложена до первого чтения.
    pub fn new(reader: R) -> Self {
        Self {
            reader: Some(reader),
            decoder: None,
            size: 0,
            hash: Hasher::new(),
            seen: false,
        }
    }
}
impl<R: BufRead> Read for Gzip<R> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        if b.is_empty() {
            return Ok(0);
        }
        loop {
            if let Some(r) = self.reader.as_mut() {
                if self.seen && r.fill_buf()?.is_empty() {
                    return Ok(0);
                }
                header(r)?;
                self.decoder = Some(DeflateDecoder::new(self.reader.take().ok_or_else(invalid)?));
                self.size = 0;
                self.hash.reset();
                self.seen = true;
            }
            let n = self.decoder.as_mut().ok_or_else(invalid)?.read(b)?;
            if n != 0 {
                self.hash.update(&b[..n]);
                self.size = self.size.wrapping_add(n as u32);
                return Ok(n);
            }
            let mut r = self.decoder.take().ok_or_else(invalid)?.into_inner();
            let mut tail = [0; 8];
            r.read_exact(&mut tail)?;
            if tail[..4] != self.hash.clone().finalize().to_le_bytes()
                || tail[4..] != self.size.to_le_bytes()
            {
                return Err(invalid());
            }
            self.reader = Some(r);
        }
    }
}
/// Записывает одну секцию GZIP с контрольной суммой.
pub struct Encoder<W> {
    inner: DeflateEncoder<W>,
    crc: Hasher,
    size: u32,
}
impl<W: Write> Encoder<W> {
    /// Пишет минимальный заголовок без пути входного файла.
    pub fn new(mut out: W, level: u32) -> io::Result<Self> {
        out.write_all(&[31, 139, 8, 0, 0, 0, 0, 0, 0, 255])?;
        Ok(Self {
            inner: DeflateEncoder::new(out, Compression::new(level)),
            crc: Hasher::new(),
            size: 0,
        })
    }
    /// Завершает DEFLATE и фиксирует контрольные поля.
    pub fn finish(self) -> io::Result<W> {
        let mut out = self.inner.finish()?;
        out.write_all(&self.crc.finalize().to_le_bytes())?;
        out.write_all(&self.size.to_le_bytes())?;
        Ok(out)
    }
}
impl<W: Write> Write for Encoder<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        let n = self.inner.write(b)?;
        self.crc.update(&b[..n]);
        self.size = self.size.wrapping_add(n as u32);
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        self.inner.flush()
    }
}
