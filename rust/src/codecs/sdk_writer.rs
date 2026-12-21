//! Ограничивает объём входа SDK. Секции LZMA2 сбрасывают словарь,
//! а длинный Alone передаётся потоковому кодеру до записи заголовка.
use super::{lzma, sdk};
use std::io::{self, Write};
const BLOCK: usize = 4 << 20;

pub(super) struct Writer<W: Write> {
    out: Option<W>,
    stream: Option<Box<lzma::Writer<W>>>,
    buf: Vec<u8>,
    level: u32,
    dict: u32,
    second: bool,
}
impl<W: Write> Writer<W> {
    /// Буферизует только текущую секцию, оставляя вывод контейнеру до первой записи.
    pub(super) fn new(out: W, level: u32, dict: u32, second: bool) -> Self {
        Self {
            out: Some(out),
            stream: None,
            buf: Vec::new(),
            level,
            dict: dict.min(lzma::DICT as u32),
            second,
        }
    }
    /// Возвращает выход для начального заголовка XZ.
    pub(super) fn destination(&mut self) -> &mut W {
        self.out.as_mut().expect("XZ header before data")
    }
    fn drain_block(&mut self) -> io::Result<()> {
        let mut packed = sdk::encode(&self.buf, self.level, self.dict, true)?;
        if packed.pop() != Some(0) {
            return Err(io::ErrorKind::InvalidData.into());
        }
        self.destination().write_all(&packed)?;
        self.buf.clear();
        Ok(())
    }
    /// Завершает поток единственным маркером. Ошибки передаются контейнеру.
    pub(super) fn finish(mut self) -> io::Result<W> {
        if let Some(w) = self.stream {
            return w.finish();
        }
        if self.second {
            if !self.buf.is_empty() {
                self.drain_block()?;
            }
            self.destination().write_all(&[0])?;
        } else {
            let bytes = sdk::encode(&self.buf, self.level, self.dict, false)?;
            self.destination().write_all(&bytes)?;
        }
        self.out.ok_or(io::ErrorKind::BrokenPipe.into())
    }
}
impl<W: Write> Write for Writer<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        if self.buf.len() == BLOCK && !b.is_empty() {
            if self.second {
                self.drain_block()?;
            } else {
                let mut w = lzma::Writer::first(
                    self.out.take().ok_or(io::ErrorKind::BrokenPipe)?,
                    self.level,
                    true,
                    self.dict,
                )?;
                w.write_all(&std::mem::take(&mut self.buf))?;
                self.stream = Some(Box::new(w));
            }
        }
        if let Some(w) = &mut self.stream {
            return w.write(b);
        }
        let n = b.len().min(BLOCK - self.buf.len());
        self.buf.extend_from_slice(&b[..n]);
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        if let Some(w) = &mut self.stream {
            return w.flush();
        }
        self.out.as_mut().ok_or(io::ErrorKind::BrokenPipe)?.flush()
    }
}
