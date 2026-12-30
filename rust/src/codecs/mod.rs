//! Потоковые кодеки Zyl для файлов, ZIP, 7z, CAB и TAR.
//! Проверка целостности выполняется при чтении до конца. Файловый API
//! публикует результат только после успешного завершения потока.
pub mod backends;
mod bcj2;
mod bcj2_write;
pub use bcj2::Bcj2Reader;
pub use bcj2_write::{BranchStreams, split_branches};
pub mod branch;
mod branch_io;
pub mod brotli;
mod byte_scan;
pub mod bz;
pub mod crc32;
mod deflate;
#[cfg(feature = "native-deflate")]
mod deflate_stream;
pub mod gzip;
mod huffman;
mod inflate;
pub mod lz4;
mod lz_reader;
#[cfg(feature = "alternate-codecs")]
mod lz_repeat;
mod lz_sections;
mod lzma;
mod matches;
mod model;
#[cfg(feature = "native-deflate")]
mod native_deflate;
pub mod ppm;
mod range;
mod riscv;
pub mod xz;
pub mod zst;
pub use inflate::mszip;
pub use lz_reader::{Lzma2Reader, LzmaReader};
#[cfg(feature = "alternate-codecs")]
mod lz_backend;
#[cfg(feature = "alternate-codecs")]
mod sdk;
#[cfg(feature = "alternate-codecs")]
mod sdk_writer;
#[cfg(feature = "alternate-codecs")]
pub use lz_backend::Writer as LzWriter;
#[cfg(not(feature = "alternate-codecs"))]
pub use lzma::Writer as LzWriter;
pub mod write {
    pub use super::deflate::DeflateEncoder;
    #[cfg(feature = "native-deflate")]
    pub use super::deflate_stream::parallel_zip;
}
pub mod bufread {
    pub use super::inflate::DeflateDecoder;
}
use anyhow::{Context, Result, bail, ensure};
use std::{
    fs::File,
    io::{self, BufReader, Read, Write},
    path::Path,
    sync::OnceLock,
};
type Checkpoint = fn() -> io::Result<()>;
static CHECK: OnceLock<Checkpoint> = OnceLock::new();
/// Устанавливает проверку отмены при запуске очереди приложения.
pub fn set_checkpoint(check: Checkpoint) {
    let _ = CHECK.set(check);
}
fn checkpoint() -> io::Result<()> {
    if let Some(f) = CHECK.get() {
        f()?
    }
    Ok(())
}
/// Глубина поиска совпадений DEFLATE от Store до плотного режима.
#[derive(Clone, Copy)]
pub struct Compression(u32);
impl Compression {
    /// Ограничивает уровень допустимым диапазоном.
    pub fn new(level: u32) -> Self {
        Self(level.min(9))
    }
    /// Минимальный уровень сжатия.
    pub const fn fast() -> Self {
        Self(1)
    }
    /// Максимальная глубина поиска.
    pub const fn best() -> Self {
        Self(9)
    }
    /// Числовой уровень для интеграции с контейнерами.
    pub const fn level(self) -> u32 {
        self.0
    }
}
impl Default for Compression {
    fn default() -> Self {
        Self(6)
    }
}
fn copy_match(out: &mut Vec<u8>, distance: usize, mut count: usize) {
    let start = out.len() - distance;
    if distance == 1 {
        out.resize(out.len() + count, out[start]);
        return;
    }
    while count != 0 {
        let n = count.min(out.len() - start);
        out.extend_from_within(start..start + n);
        count -= n;
    }
}

/// Передаёт данные порциями от источника в кодер. Ошибки записи возвращаются вызывающему коду.
pub fn compress(kind: &str, mut source: impl Read, dest: impl Write, level: u32) -> Result<()> {
    ensure!(level <= 9);
    macro_rules! feed {
        ($encoder:expr) => {{
            let mut w = $encoder;
            io::copy(&mut source, &mut w)?;
            w.finish()?;
        }};
    }
    match kind {
        "gz" => feed!(gzip::Encoder::new(dest, level)?),
        "xz" => feed!(xz::Encoder::new(dest, level)?),
        "deflate" => feed!(write::DeflateEncoder::new(dest, Compression::new(level))),
        "lzma" => feed!(LzWriter::first(dest, level, true, lzma::DICT as u32)?),
        "lzma2" => feed!(LzWriter::second(dest, level, lzma::DICT as u32)),
        _ => bail!("unknown codec"),
    }
    Ok(())
}
/// Выдаёт декодированные данные до лимита. Для транзакционной обработки
/// вызывающий код обязан отложить публикацию до проверки завершающих полей.
pub fn decompress(kind: &str, source: impl Read, mut dest: impl Write, limit: u64) -> Result<()> {
    let mut input = BufReader::with_capacity(65536, source);
    let mut pump = |r: &mut dyn Read| -> Result<()> {
        let n = io::copy(&mut r.take(limit.saturating_add(1)), &mut dest)?;
        ensure!(n <= limit, "codec output limit");
        Ok(())
    };
    match kind {
        "gz" => pump(&mut gzip::Gzip::new(&mut input))?,
        "xz" => pump(&mut xz::Reader::new(&mut input))?,
        "deflate" => pump(&mut bufread::DeflateDecoder::new(&mut input))?,
        "lzma" => pump(&mut *backends::alone(&mut input)?)?,
        "lzma2" => pump(&mut Lzma2Reader::buffered(&mut input, lzma::DICT as u32)?)?,
        _ => bail!("unknown codec"),
    }
    ensure!(input.read(&mut [0])? == 0, "trailing data");
    Ok(())
}
/// Сжимает срез в памяти. Для больших потоков используйте compress.
pub fn encode(kind: &str, data: &[u8], level: u32) -> Result<Vec<u8>> {
    let mut out = Vec::new();
    compress(kind, data, &mut out, level)?;
    Ok(out)
}
/// Проверяет поток и возвращает не более limit байт.
pub fn decode(kind: &str, data: &[u8], limit: usize) -> Result<Vec<u8>> {
    let mut out = Vec::new();
    decompress(kind, data, &mut out, limit as u64)?;
    Ok(out)
}
/// Обрабатывает обычный файл без перезаписи существующего назначения.
pub fn file(kind: &str, src: &Path, dest: &Path, pack: bool, level: u32) -> Result<()> {
    let input = File::open(src)?;
    let meta = input.metadata()?;
    ensure!(meta.is_file());
    let parent = dest.parent().context("missing parent")?;
    let mut tmp = tempfile::NamedTempFile::new_in(if parent.as_os_str().is_empty() {
        Path::new(".")
    } else {
        parent
    })?;
    if pack {
        compress(kind, &input, &mut tmp, level)?
    } else {
        decompress(kind, &input, &mut tmp, 1 << 44)?
    }
    let after = input.metadata()?;
    ensure!(
        meta.len() == after.len() && meta.modified()? == after.modified()?,
        "source changed"
    );
    tmp.as_file().sync_all()?;
    tmp.persist_noclobber(dest)?;
    Ok(())
}
