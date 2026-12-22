//! Чтение и запись кадров LZ4 без внешнего кодека. Сохраняет 64 КиБ
//! истории только для зависимых блоков. Проверяет все заявленные суммы.
pub mod block;
mod hash;
use std::io::{self, Read, Write};
const MAGIC: u32 = 0x184d2204;
const BLOCK: usize = 256 << 10;
const RAW: u32 = 1 << 31;
fn invalid() -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, "invalid LZ4 stream")
}
fn word(r: &mut impl Read) -> io::Result<u32> {
    let mut b = [0; 4];
    r.read_exact(&mut b)?;
    Ok(u32::from_le_bytes(b))
}

/// Потоковая запись независимых блоков с суммой всего содержимого.
pub struct FrameEncoder<W> {
    out: W,
    encoder: block::Encoder,
    buf: Vec<u8>,
    packed: Vec<u8>,
    hash: hash::Hash,
    started: bool,
}
impl<W: Write> FrameEncoder<W> {
    /// Начинает новый поток. Заголовок записывается при первой выдаче данных.
    pub fn new(out: W) -> Self {
        Self {
            out,
            encoder: Default::default(),
            buf: Vec::with_capacity(BLOCK),
            packed: Vec::new(),
            hash: Default::default(),
            started: false,
        }
    }
    fn emit(&mut self) -> io::Result<()> {
        if !self.started {
            let descriptor = [0x64, 0x50];
            self.out.write_all(&MAGIC.to_le_bytes())?;
            self.out.write_all(&descriptor)?;
            self.out.write_all(&[(hash::sum(&descriptor) >> 8) as u8])?;
            self.started = true;
        }
        if self.buf.is_empty() {
            return Ok(());
        }
        self.hash.add(&self.buf);
        self.encoder.encode(&self.buf, &mut self.packed);
        let (data, flag) = if self.packed.len() < self.buf.len() {
            (&self.packed, 0)
        } else {
            (&self.buf, RAW)
        };
        self.out
            .write_all(&(data.len() as u32 | flag).to_le_bytes())?;
        self.out.write_all(data)?;
        self.buf.clear();
        Ok(())
    }
    /// Завершает последний блок и возвращает приёмник после записи суммы.
    pub fn finish(mut self) -> io::Result<W> {
        self.emit()?;
        self.out.write_all(&[0; 4])?;
        self.out.write_all(&self.hash.value().to_le_bytes())?;
        self.out.flush()?;
        Ok(self.out)
    }
}
impl<W: Write> Write for FrameEncoder<W> {
    fn write(&mut self, src: &[u8]) -> io::Result<usize> {
        if self.buf.len() == BLOCK {
            self.emit()?
        }
        let n = src.len().min(BLOCK - self.buf.len());
        self.buf.extend_from_slice(&src[..n]);
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        self.emit()?;
        self.out.flush()
    }
}
#[derive(Default)]
struct Frame {
    flags: u8,
    limit: usize,
    size: Option<u64>,
    total: u64,
    hash: hash::Hash,
}
/// Читает последовательные кадры с независимыми и связанными блоками.
pub struct FrameDecoder<R> {
    input: R,
    frame: Frame,
    bytes: Vec<u8>,
    pos: usize,
    packed: Vec<u8>,
    seen: bool,
}
impl<R: Read> FrameDecoder<R> {
    /// Ограничивает память размером блока, не выделяет её по длине файла.
    pub fn new(input: R) -> Self {
        Self {
            input,
            frame: Frame::default(),
            bytes: vec![],
            pos: 0,
            packed: vec![],
            seen: false,
        }
    }
    fn start(&mut self) -> io::Result<bool> {
        loop {
            let mut magic = [0; 4];
            if self.input.read(&mut magic[..1])? == 0 {
                return if self.seen { Ok(false) } else { Err(invalid()) };
            }
            self.input.read_exact(&mut magic[1..])?;
            match u32::from_le_bytes(magic) {
                MAGIC => break,
                0x184d2a50..=0x184d2a5f => {
                    let n = word(&mut self.input)? as u64;
                    if io::copy(&mut self.input.by_ref().take(n), &mut io::sink())? != n {
                        return Err(invalid());
                    }
                    self.seen = true;
                }
                _ => return Err(invalid()),
            }
        }
        let mut d = [0; 11];
        self.input.read_exact(&mut d[..2])?;
        let flags = d[0];
        if flags & 0xc3 != 0x40 || d[1] & 0x8f != 0 || d[1] < 0x40 {
            return Err(invalid());
        }
        let n = if flags & 8 != 0 { 10 } else { 2 };
        self.input.read_exact(&mut d[2..=n])?;
        if d[n] != (hash::sum(&d[..n]) >> 8) as u8 {
            return Err(invalid());
        }
        let size = if n == 10 {
            Some(u64::from_le_bytes(
                d[2..10].try_into().map_err(|_| invalid())?,
            ))
        } else {
            None
        };
        self.frame = Frame {
            flags,
            limit: 1usize << (8 + 2 * (d[1] >> 4)),
            size,
            ..Default::default()
        };
        self.bytes.clear();
        self.pos = 0;
        self.seen = true;
        Ok(true)
    }
    fn refill(&mut self) -> io::Result<bool> {
        loop {
            if self.frame.limit == 0 && !self.start()? {
                return Ok(false);
            }
            let f = &mut self.frame;
            let header = word(&mut self.input)?;
            if header == 0 {
                if f.size.is_some_and(|v| v != f.total)
                    || (f.flags & 4 != 0 && word(&mut self.input)? != f.hash.value())
                {
                    return Err(invalid());
                }
                f.limit = 0;
                continue;
            }
            let n = (header & !RAW) as usize;
            if n > f.limit {
                return Err(invalid());
            }
            self.packed.resize(n, 0);
            self.input.read_exact(&mut self.packed)?;
            if f.flags & 16 != 0 && word(&mut self.input)? != hash::sum(&self.packed) {
                return Err(invalid());
            }
            let keep = if f.flags & 32 == 0 {
                self.bytes.len().min(65536)
            } else {
                0
            };
            let start = self.bytes.len() - keep;
            self.bytes.copy_within(start.., 0);
            self.bytes.truncate(keep);
            self.pos = keep;
            if header & RAW != 0 {
                self.bytes.extend_from_slice(&self.packed)
            } else {
                block::decode(&self.packed, &mut self.bytes, f.limit)?
            }
            let new = &self.bytes[keep..];
            f.total = f.total.checked_add(new.len() as u64).ok_or_else(invalid)?;
            if f.size.is_some_and(|v| v < f.total) {
                return Err(invalid());
            }
            if f.flags & 4 != 0 {
                f.hash.add(new)
            }
            if !new.is_empty() {
                return Ok(true);
            }
        }
    }
}
impl<R: Read> Read for FrameDecoder<R> {
    fn read(&mut self, out: &mut [u8]) -> io::Result<usize> {
        if out.is_empty() || self.pos == self.bytes.len() && !self.refill()? {
            return Ok(0);
        }
        let n = out.len().min(self.bytes.len() - self.pos);
        out[..n].copy_from_slice(&self.bytes[self.pos..self.pos + n]);
        self.pos += n;
        Ok(n)
    }
}
