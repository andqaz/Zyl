//! Последовательное чтение LZMA и LZMA2 для 7z, XZ и одиночных потоков.
//! Словарь растёт по фактическому выводу и переживает границы секций.
use super::{copy_match, model::Model, range::Decoder};
use anyhow::{Context, Result, ensure};
use std::io::{self, BufRead, BufReader, Read};
const STEP: usize = 1 << 16;
struct Window {
    bytes: Vec<u8>,
    cursor: usize,
    dict: usize,
}
impl Window {
    fn new(dict: usize) -> Result<Self> {
        ensure!(dict <= 256 << 20, "LZMA dictionary exceeds 256 MiB");
        Ok(Self {
            bytes: Vec::new(),
            cursor: 0,
            dict: dict.max(4096),
        })
    }
    fn compact(&mut self) {
        let skip = self.cursor.saturating_sub(self.dict) / STEP * STEP;
        // Амортизируем копирование длинного словаря между порциями вывода.
        if skip >= self.dict.clamp(STEP, 4 << 20) {
            self.bytes.copy_within(skip.., 0);
            self.bytes.truncate(self.bytes.len() - skip);
            self.cursor -= skip;
        }
    }
    fn read(&mut self, b: &mut [u8]) -> usize {
        let n = b.len().min(self.bytes.len() - self.cursor);
        b[..n].copy_from_slice(&self.bytes[self.cursor..self.cursor + n]);
        self.cursor += n;
        n
    }
    fn symbol(
        &mut self,
        model: &mut Model,
        r: &mut Decoder<impl BufRead>,
        remaining: u64,
    ) -> Result<Option<usize>> {
        let (len, d) = model.symbol(r, &self.bytes, 0, 0, 0)?;
        if d == 0 {
            ensure!(remaining > 0);
            self.bytes.push(len as u8);
            Ok(Some(1))
        } else if len == 0 {
            Ok(None)
        } else {
            ensure!(
                d <= self.dict && d <= self.bytes.len() && len as u64 <= remaining,
                "invalid LZMA match"
            );
            copy_match(&mut self.bytes, d, len);
            Ok(Some(len))
        }
    }
}
/// Читатель потока LZMA с известным размером или завершающим маркером.
pub struct LzmaReader<R> {
    range: Decoder<BufReader<R>>,
    window: Window,
    model: Model,
    remaining: u64,
    end: bool,
    strict: bool,
}
impl<R: Read> LzmaReader<R> {
    /// Создаёт декодер данных 7z. Длина и свойства берутся из метаданных блока.
    pub fn new(input: R, size: u64, props: u8, dict: u32) -> io::Result<Self> {
        Ok(Self {
            range: Decoder::new(BufReader::new(input)).map_err(io::Error::other)?,
            window: Window::new(dict as usize).map_err(io::Error::other)?,
            model: Model::new(props, false).map_err(io::Error::other)?,
            remaining: size,
            end: false,
            strict: false,
        })
    }
    pub(crate) fn alone(mut input: R) -> Result<Self> {
        let mut h = [0; 13];
        input.read_exact(&mut h)?;
        let mut r = Self::new(
            input,
            u64::from_le_bytes(h[5..].try_into()?),
            h[0],
            u32::from_le_bytes(h[1..5].try_into()?),
        )?;
        r.strict = true;
        Ok(r)
    }
    fn fill(&mut self) -> Result<()> {
        crate::checkpoint()?;
        self.window.compact();
        while self.window.bytes.len() - self.window.cursor < STEP {
            if self.remaining == 0 && self.range.done() && (!self.strict || self.range.empty()?) {
                self.end = true;
                break;
            }
            if let Some(n) = self
                .window
                .symbol(&mut self.model, &mut self.range, self.remaining)?
            {
                if self.remaining != u64::MAX {
                    self.remaining -= n as u64;
                }
            } else {
                ensure!(
                    matches!(self.remaining, 0 | u64::MAX)
                        && self.range.done()
                        && (!self.strict || self.range.empty()?),
                    "invalid LZMA termination"
                );
                self.end = true;
                break;
            }
        }
        Ok(())
    }
}
impl<R: Read> Read for LzmaReader<R> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        if !b.is_empty() && !self.end && self.window.cursor == self.window.bytes.len() {
            self.fill().map_err(io::Error::other)?
        }
        Ok(self.window.read(b))
    }
}
/// Декодер LZMA2. После нулевого маркера оставляет хвост XZ доступным.
pub struct Lzma2Reader<R>(Payload<R>);

enum Payload<R> {
    Own(Box<LocalReader<R>>),
    #[cfg(feature = "alternate-codecs")]
    Sdk(Box<super::sdk::Decoder<R>>),
    #[cfg(feature = "alternate-codecs")]
    Alt(Box<lzma_rust2::Lzma2Reader<Counted<R>>>),
}

// Индекс XZ учитывает ровно прочитанные байты, включая управляющий маркер.
#[cfg(feature = "alternate-codecs")]
struct Counted<R>(R, usize);

#[cfg(feature = "alternate-codecs")]
impl<R: Read> Read for Counted<R> {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        let n = self.0.read(buf)?;
        self.1 = self.1.checked_add(n).ok_or(io::ErrorKind::InvalidData)?;
        Ok(n)
    }
}

#[cfg(feature = "alternate-codecs")]
fn large_dictionary(dict: u32, output_size: u64) -> bool {
    // 7-Zip задаёт словарь 32 МиБ и для коротких записей. Резервируем
    // расширенное окно только для крупных потоков с известной длиной.
    output_size > 16 << 20 && dict > 16 << 20 && dict <= 32 << 20
}

#[cfg(all(test, feature = "alternate-codecs"))]
#[test]
fn large_dictionary_requires_a_large_output_and_bounded_window() {
    assert!(!large_dictionary(32 << 20, 0));
    assert!(!large_dictionary(32 << 20, 16 << 20));
    assert!(large_dictionary(24 << 20, 20 << 20));
    assert!(large_dictionary(32 << 20, 27 << 20));
    assert!(!large_dictionary(48 << 20, u64::MAX));
}

impl<R: BufRead> Lzma2Reader<R> {
    /// Открывает буферизованный поток с точным учётом границ XZ и 7z.
    pub fn buffered(input: R, dict: u32) -> io::Result<Self> {
        Self::buffered_sized(input, dict, 0)
    }

    /// Открывает LZMA2 с известным размером результата кодера 7z.
    /// Нулевой размер означает неизвестную длину. Ошибки выделения памяти
    /// передаются вызывающему коду до чтения первого байта.
    pub fn buffered_sized(input: R, dict: u32, _output_size: u64) -> io::Result<Self> {
        #[cfg(feature = "alternate-codecs")]
        let large = large_dictionary(dict, _output_size);
        #[cfg(feature = "alternate-codecs")]
        if super::backends::sdk(
            large
                || cfg!(any(
                    target_os = "macos",
                    all(windows, target_env = "msvc", target_arch = "x86_64")
                )),
        ) && (large || (4096..=16 << 20).contains(&dict))
            && let Some(prop) = (0u8..=26).find(|&v| (2 + u32::from(v & 1)) << (11 + v / 2) == dict)
        {
            return Ok(Self(Payload::Sdk(Box::new(super::sdk::Decoder::new(
                input, [prop; 5], true, None,
            )?))));
        }
        Self::new(input, dict)
    }
}
impl<R: Read> Lzma2Reader<R> {
    /// Выбирает декодер до чтения заголовка. Для больших словарей сохраняет
    /// растущее окно Zyl, не резервируя весь заявленный объём заранее.
    pub fn new(input: R, dict: u32) -> io::Result<Self> {
        #[cfg(feature = "alternate-codecs")]
        if super::backends::alternate(!cfg!(target_os = "macos"))
            && (4096..=16 << 20).contains(&dict)
        {
            return Ok(Self(Payload::Alt(Box::new(lzma_rust2::Lzma2Reader::new(
                Counted(input, 0),
                dict,
                None,
            )))));
        }
        Ok(Self(Payload::Own(Box::new(LocalReader::new(input, dict)?))))
    }
    pub(crate) fn into_parts(self) -> (R, usize) {
        match self.0 {
            Payload::Own(reader) => (reader.input, reader.consumed),
            #[cfg(feature = "alternate-codecs")]
            Payload::Sdk(reader) => reader.into_parts(),
            #[cfg(feature = "alternate-codecs")]
            Payload::Alt(reader) => {
                let Counted(r, n) = reader.into_inner();
                (r, n)
            }
        }
    }
}
impl<R: Read> Read for Lzma2Reader<R> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        match &mut self.0 {
            Payload::Own(reader) => reader.read(b),
            #[cfg(feature = "alternate-codecs")]
            Payload::Sdk(reader) => reader.read(b),
            #[cfg(feature = "alternate-codecs")]
            Payload::Alt(reader) => {
                crate::checkpoint()?;
                reader.read(b)
            }
        }
    }
}
struct LocalReader<R> {
    input: R,
    window: Window,
    model: Option<Model>,
    props: Option<u8>,
    initialized: bool,
    end: bool,
    payload: Vec<u8>,
    pub(crate) consumed: usize,
}
impl<R: Read> LocalReader<R> {
    /// Проверяет предел словаря до первого декодирования.
    pub fn new(input: R, dict: u32) -> io::Result<Self> {
        Ok(Self {
            input,
            window: Window::new(dict as usize).map_err(io::Error::other)?,
            model: None,
            props: None,
            initialized: false,
            end: false,
            payload: Vec::new(),
            consumed: 0,
        })
    }
    fn bytes<const N: usize>(&mut self) -> Result<[u8; N]> {
        let mut a = [0; N];
        self.input.read_exact(&mut a)?;
        self.consumed += N;
        Ok(a)
    }
    fn fill(&mut self) -> Result<()> {
        crate::checkpoint()?;
        let c = self.bytes::<1>()?[0];
        if c == 0 {
            self.end = true;
            return Ok(());
        }
        if c == 1 || c >= 224 {
            self.window.bytes.clear();
            self.window.cursor = 0;
            self.initialized = true;
            self.props = None;
            self.model = None;
        }
        ensure!(self.initialized, "missing LZMA2 dictionary reset");
        self.window.compact();
        let mut n = u16::from_be_bytes(self.bytes()?) as usize + 1;
        if c < 128 {
            ensure!(c <= 2, "reserved LZMA2 control");
            let at = self.window.bytes.len();
            self.window.bytes.resize(at + n, 0);
            self.input.read_exact(&mut self.window.bytes[at..])?;
            self.consumed += n;
            return Ok(());
        }
        n += usize::from(c & 31) << 16;
        let packed = u16::from_be_bytes(self.bytes()?) as usize + 1;
        if c >= 192 {
            self.props = Some(self.bytes::<1>()?[0]);
        }
        if c >= 160 {
            self.model = Some(Model::new(self.props.context("missing properties")?, true)?)
        }
        let model = self.model.as_mut().context("missing LZMA2 model")?;
        self.payload.resize(packed, 0);
        self.input.read_exact(&mut self.payload)?;
        self.consumed += packed;
        let mut range = Decoder::new(self.payload.as_slice())?;
        while n != 0 {
            n -= self
                .window
                .symbol(model, &mut range, n as u64)?
                .context("early LZMA2 marker")?;
        }
        ensure!(range.done() && range.empty()?, "invalid LZMA2 termination");
        Ok(())
    }
}
impl<R: Read> Read for LocalReader<R> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        if !b.is_empty() && !self.end && self.window.cursor == self.window.bytes.len() {
            self.fill().map_err(io::Error::other)?
        }
        Ok(self.window.read(b))
    }
}
