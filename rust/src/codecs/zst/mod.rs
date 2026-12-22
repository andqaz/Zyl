//! Кодек Zstandard. Управляет кадрами, ограниченным окном и проверкой
//! целостности. Для блоков формата ZYL действует собственный предел окна.
mod bits;
#[cfg(feature = "alternate-codecs")]
mod bulk;
mod checksum;
mod distribution;
mod encode;
mod encode_literals;
mod encode_seq;
mod search;
pub use encode::{Encoder, compress};
mod fse;
mod literals;
mod sequences;
use std::io::{self, Read};

const BLOCK: usize = 128 << 10;

/// Пробует сжать короткий текстовый хвост ZYL в отдельный кадр.
/// Возвращает None для обычного пути, ошибки кодирования передаёт вызывающему коду.
#[cfg(feature = "alternate-codecs")]
pub fn compress_text_tail(src: &[u8]) -> Option<io::Result<Vec<u8>>> {
    if src.len() > 2 * BLOCK || crate::backends::forced().is_some() {
        return None;
    }
    bulk::text_tail(src)
}

/// Кодирует самостоятельный кадр после фильтра x86. На стандартном уровне
/// ZYL подбирает параметры для адресов, иначе сохраняет обычный профиль.
/// Ошибки выделения памяти и настройки кодека передаются вызывающему коду.
pub fn compress_x86(src: &[u8], level: i32) -> io::Result<Vec<u8>> {
    #[cfg(feature = "alternate-codecs")]
    if level == 9
        && (BULK_MIN..=encode::WINDOW).contains(&src.len())
        && crate::backends::forced().is_none()
    {
        return bulk::compress_x86(src);
    }
    compress(src, level)
}
// Порог включает короткие страницы индекса. Повторное использование
// контекста избавляет от создания отдельного потокового словаря для них.
#[cfg(feature = "alternate-codecs")]
const BULK_MIN: usize = 512;
const MAGIC: u32 = 0xfd2fb528;
fn invalid() -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, "invalid Zstandard data")
}
fn read(r: &mut impl Read, n: usize) -> io::Result<u64> {
    let mut b = [0; 8];
    r.read_exact(&mut b[..n])?;
    Ok(u64::from_le_bytes(b))
}
/// Последовательный декодер независимых кадров без внешнего словаря.
pub struct Decoder<R> {
    src: R,
    buf: Vec<u8>,
    pos: usize,
    packed: Vec<u8>,
    state: sequences::State,
    window: usize,
    max: usize,
    left: Option<u64>,
    hash: Option<checksum::Hash>,
    seen: bool,
    active: bool,
}
impl<R: Read> Decoder<R> {
    /// Создаёт декодер с максимальным окном 128 МиБ без предварительного выделения окна.
    pub fn new(src: R) -> Self {
        Self {
            src,
            buf: vec![],
            pos: 0,
            packed: vec![],
            state: Default::default(),
            window: 0,
            max: 128 << 20,
            left: None,
            hash: None,
            seen: false,
            active: false,
        }
    }
    fn start(&mut self) -> io::Result<bool> {
        loop {
            let mut magic = [0u8; 4];
            if self.src.read(&mut magic[..1])? == 0 {
                return if self.seen { Ok(false) } else { Err(invalid()) };
            }
            self.src.read_exact(&mut magic[1..])?;
            match u32::from_le_bytes(magic) {
                MAGIC => break,
                0x184d2a50..=0x184d2a5f => {
                    let n = read(&mut self.src, 4)?;
                    if io::copy(&mut self.src.by_ref().take(n), &mut io::sink())? != n {
                        return Err(invalid());
                    }
                    self.seen = true
                }
                _ => return Err(invalid()),
            }
        }
        let flags = read(&mut self.src, 1)? as usize;
        if flags & 8 != 0 {
            return Err(invalid());
        }
        let single = flags & 32 != 0;
        let mut window = 0;
        if !single {
            let w = read(&mut self.src, 1)?;
            let base = 1u64 << (10 + (w >> 3));
            window = base + (base >> 3) * (w & 7)
        }
        if read(&mut self.src, [0, 1, 2, 4][flags & 3])? != 0 {
            return Err(io::Error::new(
                io::ErrorKind::Unsupported,
                "Zstandard dictionary required",
            ));
        }
        let n = [usize::from(single), 2, 4, 8][flags >> 6];
        self.left = if n == 0 {
            None
        } else {
            Some(read(&mut self.src, n)? + if n == 2 { 256 } else { 0 })
        };
        if single {
            window = self.left.ok_or_else(invalid)?
        }
        if window > self.max as u64 {
            return Err(invalid());
        }
        self.window = window as usize;
        self.buf.clear();
        self.pos = 0;
        self.state = sequences::State::default();
        self.state.offsets = [1, 4, 8];
        self.hash = (flags & 4 != 0).then(checksum::Hash::default);
        self.seen = true;
        self.active = true;
        Ok(true)
    }
    fn refill(&mut self) -> io::Result<bool> {
        loop {
            if !self.active && !self.start()? {
                return Ok(false);
            }
            let header = read(&mut self.src, 3)? as usize;
            let size = header >> 3;
            let max = BLOCK.min(self.window);
            if size > max {
                return Err(invalid());
            }
            if self.buf.len() > self.window + BLOCK * 4 {
                let offset = self.buf.len() - self.window;
                self.buf.copy_within(offset.., 0);
                self.buf.truncate(self.window)
            }
            self.pos = self.buf.len();
            match (header >> 1) & 3 {
                0 => {
                    self.buf.resize(self.pos + size, 0);
                    self.src.read_exact(&mut self.buf[self.pos..])?
                }
                1 => self
                    .buf
                    .resize(self.pos + size, read(&mut self.src, 1)? as u8),
                2 => {
                    self.packed.resize(size, 0);
                    self.src.read_exact(&mut self.packed)?;
                    self.state
                        .block(&self.packed, &mut self.buf, self.pos + max, self.window)?
                }
                _ => return Err(invalid()),
            }
            let bytes = &self.buf[self.pos..];
            if let Some(left) = &mut self.left {
                *left = left.checked_sub(bytes.len() as u64).ok_or_else(invalid)?
            }
            if let Some(h) = &mut self.hash {
                h.add(bytes)
            }
            if header & 1 != 0 {
                if self.left.is_some_and(|v| v != 0) {
                    return Err(invalid());
                }
                if let Some(h) = self.hash.take() {
                    if read(&mut self.src, 4)? != h.value() as u64 {
                        return Err(invalid());
                    }
                }
                self.active = false;
            }
            if !bytes.is_empty() {
                return Ok(true);
            }
        }
    }
}
impl<R: Read> Read for Decoder<R> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        if b.is_empty() || self.pos == self.buf.len() && !self.refill()? {
            return Ok(0);
        }
        let n = b.len().min(self.buf.len() - self.pos);
        b[..n].copy_from_slice(&self.buf[self.pos..self.pos + n]);
        self.pos += n;
        Ok(n)
    }
}
/// Распаковывает кадр ZYL без возможности превысить заявленный размер.
pub fn decompress(data: &[u8], size: usize) -> io::Result<Vec<u8>> {
    #[cfg(feature = "alternate-codecs")]
    if crate::backends::alternate(size >= BULK_MIN) && !data.is_empty() {
        if size <= encode::WINDOW && bulk::single_frame(data, size) {
            return bulk::decompress(data, size);
        }
        let mut reader = zstd::stream::Decoder::with_buffer(data)?;
        reader.window_log_max(20)?;
        let mut output = Vec::with_capacity(size);
        reader.take(size as u64 + 1).read_to_end(&mut output)?;
        if output.len() != size {
            return Err(invalid());
        }
        return Ok(output);
    }
    let mut d = Decoder::new(data);
    d.max = 1 << 20;
    let mut out = Vec::with_capacity(size);
    d.take(size as u64 + 1).read_to_end(&mut out)?;
    if out.len() != size {
        return Err(invalid());
    }
    Ok(out)
}
