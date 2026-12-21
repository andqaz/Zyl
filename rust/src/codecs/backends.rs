//! Выбор реализации до чтения первой записи. Контейнеры 7z, ZYL и TAR
//! остаются владельцами лимитов и проверки целостности. Ошибка декодера
//! не вызывает повторного чтения другим алгоритмом.
use std::io::{self, Read, Write};

/// Применяет настройку процесса к выбору кодека для конкретной операции.
pub(crate) fn alternate(preferred: bool) -> bool {
    #[cfg(feature = "alternate-codecs")]
    {
        forced().unwrap_or(preferred)
    }
    #[cfg(not(feature = "alternate-codecs"))]
    {
        let _ = preferred;
        false
    }
}

/// Возвращает явное указание для контрольных прогонов без автоподбора.
#[cfg(feature = "alternate-codecs")]
pub(crate) fn forced() -> Option<bool> {
    use std::sync::LazyLock;
    static MODE: LazyLock<Option<bool>> =
        LazyLock::new(|| match std::env::var("ZYL_CODECS").as_deref() {
            Ok("own") => Some(false),
            Ok("alt") => Some(true),
            _ => None,
        });
    *MODE
}

/// Выбирает SDK только для LZMA, не меняя настройки других семейств.
#[cfg(feature = "alternate-codecs")]
pub(super) fn sdk(preferred: bool) -> bool {
    static SDK: std::sync::LazyLock<bool> =
        std::sync::LazyLock::new(|| std::env::var("ZYL_CODECS").as_deref() == Ok("sdk"));
    *SDK || (forced().is_none() && preferred)
}

/// Читает LZMA Alone. Не доверяет размеру словаря из заголовка.
pub(crate) fn alone<'a>(mut input: impl io::BufRead + 'a) -> anyhow::Result<Box<dyn Read + 'a>> {
    let mut header = [0; 13];
    input.read_exact(&mut header)?;
    let dict = u32::from_le_bytes(header[1..5].try_into()?);
    #[cfg(feature = "alternate-codecs")]
    if sdk(cfg!(any(
        target_os = "macos",
        all(windows, target_env = "msvc", target_arch = "x86_64")
    ))) && (4096..=16 << 20).contains(&dict)
        && matches!(header[0], 93 | 94)
    {
        let size = u64::from_le_bytes(header[5..].try_into()?);
        return Ok(Box::new(super::sdk::Decoder::new(
            input,
            header[..5].try_into()?,
            false,
            (size != u64::MAX).then_some(size),
        )?));
    }
    let input = io::Cursor::new(header).chain(input);
    #[cfg(feature = "alternate-codecs")]
    if alternate(!cfg!(target_os = "macos"))
        && (4096..=16 << 20).contains(&dict)
        && matches!(header[0], 93 | 94)
    {
        let mut reader = lzma_rust2::LzmaReader::new_mem_limit(input, 32 * 1024, None)?;
        reader.set_relaxed_end_condition(false);
        return Ok(Box::new(reader));
    }
    anyhow::ensure!(dict <= 256 << 20, "LZMA dictionary exceeds 256 MiB");
    Ok(Box::new(super::LzmaReader::alone(input)?))
}

/// Открывает LZMA из 7z. Крупные словари обслуживает растущее окно Zyl.
pub fn lzma<'a>(
    input: impl Read + 'a,
    size: u64,
    props: u8,
    dict: u32,
) -> io::Result<Box<dyn Read + 'a>> {
    #[cfg(feature = "alternate-codecs")]
    if sdk(cfg!(any(
        target_os = "macos",
        all(windows, target_env = "msvc", target_arch = "x86_64")
    ))) && (4096..=16 << 20).contains(&dict)
        && props == 93
    {
        let mut header = [props; 5];
        header[1..].copy_from_slice(&dict.to_le_bytes());
        return Ok(Box::new(super::sdk::Decoder::new(
            io::BufReader::with_capacity(65536, input),
            header,
            false,
            Some(size),
        )?));
    }
    #[cfg(feature = "alternate-codecs")]
    if alternate(true) && (4096..=16 << 20).contains(&dict) && props == 93 {
        let mut reader = lzma_rust2::LzmaReader::new_with_props(
            io::BufReader::new(input),
            size,
            props,
            dict,
            None,
        )?;
        reader.set_relaxed_end_condition(false);
        return Ok(Box::new(reader));
    }
    Ok(Box::new(super::LzmaReader::new(input, size, props, dict)?))
}

/// Читает один блок BZip2 в 7z или все последовательные потоки TAR.BZ2.
pub fn bzip<'a>(input: impl Read + 'a, concat: bool) -> Box<dyn Read + 'a> {
    #[cfg(feature = "alternate-codecs")]
    if alternate(false) {
        if concat {
            return Box::new(bzip2::read::MultiBzDecoder::new(input));
        }
        return Box::new(bzip2::read::BzDecoder::new(input));
    }
    Box::new(super::bz::Decoder::new(input, concat))
}

/// Открывает Zstandard с тем же пределом истории 128 МиБ, что и у Zyl.
pub fn zstandard<'a>(input: impl Read + 'a) -> io::Result<Box<dyn Read + 'a>> {
    #[cfg(feature = "alternate-codecs")]
    if alternate(true) {
        let mut reader = zstd::stream::Decoder::new(input)?;
        reader.window_log_max(27)?;
        return Ok(Box::new(reader));
    }
    Ok(Box::new(super::zst::Decoder::new(input)))
}

/// Записывает BZip2 до конца, включая CRC. Параллельный кодер Zyl
/// сохраняет преимущество на больших многоблочных входах.
pub fn write_bzip(
    out: impl Write,
    level: u32,
    emit: impl FnOnce(&mut dyn Write) -> anyhow::Result<()>,
) -> anyhow::Result<()> {
    #[cfg(feature = "alternate-codecs")]
    if alternate(level >= 4 && std::thread::available_parallelism().is_ok_and(|n| n.get() <= 2)) {
        let mut w = bzip2::write::BzEncoder::new(out, bzip2::Compression::new(level.clamp(1, 9)));
        emit(&mut w)?;
        w.finish()?;
        return Ok(());
    }
    let mut w = super::bz::Encoder::new(out, level);
    emit(&mut w)?;
    w.finish()?;
    Ok(())
}

/// Передаёт TAR или отдельный файл в Zstandard с проверяемой контрольной суммой.
pub fn write_zstandard(
    out: impl Write,
    level: i32,
    emit: impl FnOnce(&mut dyn Write) -> anyhow::Result<()>,
) -> anyhow::Result<()> {
    #[cfg(feature = "alternate-codecs")]
    if alternate(true) {
        let mut w = zstd::stream::Encoder::new(out, level)?;
        w.include_checksum(true)?;
        emit(&mut w)?;
        w.finish()?;
        return Ok(());
    }
    let mut w = super::zst::Encoder::new(out, level)?;
    emit(&mut w)?;
    w.finish()?;
    Ok(())
}
