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
    batch_limit: usize,
    allow_repeats: bool,
    used_repeats: bool,
}
impl<W: Write> Writer<W> {
    /// Буферизует одну секцию, оставляя вывод контейнеру до первой записи.
    pub(super) fn new(out: W, level: u32, dict: u32, second: bool) -> Self {
        Self {
            out: Some(out),
            stream: None,
            buf: Vec::new(),
            level,
            dict: dict.min(lzma::DICT as u32),
            second,
            batch_limit: BLOCK,
            allow_repeats: false,
            used_repeats: false,
        }
    }
    /// Для 7z обрабатывает пару независимых секций за раз.
    /// Ограничиваем словарь и уровень, чтобы не удваивать большие окна SDK.
    pub(super) fn solid(out: W, level: u32, dict: u32) -> Self {
        let mut writer = Self::new(out, level, dict, true);
        if level == 5 && dict <= BLOCK as u32 {
            writer.batch_limit = 2 * BLOCK;
            writer.allow_repeats = dict == BLOCK as u32;
        }
        writer
    }
    /// Возвращает выход для начального заголовка XZ.
    pub(super) fn destination(&mut self) -> &mut W {
        self.out.as_mut().expect("XZ header before data")
    }
    fn drain_block(&mut self) -> io::Result<()> {
        let (level, dict) = (self.level, self.dict);
        let encode = |data: &[u8]| {
            let mut packed = sdk::encode(data, level, dict, true)?;
            if packed.pop() != Some(0) {
                return Err(io::Error::from(io::ErrorKind::InvalidData));
            }
            Ok(packed)
        };
        // Границы секций и порядок записи не зависят от порядка завершения.
        // Маркер конца всего потока добавляется только в finish.
        if self.buf.len() > BLOCK {
            let data = self.buf.as_slice();
            let (a, b) = data.split_at(BLOCK);
            let allow = self.allow_repeats;
            let (first, second) = rayon::join(
                || encode(a),
                || {
                    if allow && let Some(bytes) = super::lz_repeat::candidate(data, BLOCK)? {
                        return Ok((bytes, true));
                    }
                    encode(b).map(|bytes| (bytes, false))
                },
            );
            let (first, (mut second, mut reused)) = (first?, second?);
            // При очень плотном первом блоке обычный поиск может быть выгоднее
            // ссылок с литералами. Сравниваем только в этом пограничном случае.
            if reused
                && second.len() as u64 * BLOCK as u64 * 2 >= first.len() as u64 * b.len() as u64
            {
                let plain = encode(b)?;
                if plain.len() <= second.len() {
                    second = plain;
                    reused = false;
                }
            }
            self.used_repeats |= reused;
            self.destination().write_all(&first)?;
            self.destination().write_all(&second)?;
        } else {
            let packed = encode(&self.buf)?;
            self.destination().write_all(&packed)?;
        }
        self.buf.clear();
        Ok(())
    }
    /// Завершает поток единственным маркером. Ошибки передаются контейнеру.
    pub(super) fn finish(self) -> io::Result<W> {
        self.finish_with_window().map(|(out, _)| out)
    }
    /// Возвращает фактически необходимое окно для заголовка 7z.
    pub(super) fn finish_with_window(mut self) -> io::Result<(W, u32)> {
        if let Some(w) = self.stream {
            return Ok((w.finish()?, self.dict));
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
        let window = if self.used_repeats {
            BLOCK as u32
        } else {
            self.dict
        };
        Ok((self.out.ok_or(io::ErrorKind::BrokenPipe)?, window))
    }
}
impl<W: Write> Write for Writer<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        if self.buf.len() == self.batch_limit && !b.is_empty() {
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
        let n = b.len().min(self.batch_limit - self.buf.len());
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
