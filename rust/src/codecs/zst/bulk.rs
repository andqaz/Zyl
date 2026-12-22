//! Независимые кадры ZYL до 1 МиБ. Поток сохраняет рабочую память Zstandard,
//! но не переносит словарь между кадрами, чтобы сохранить произвольный доступ.
use std::{cell::RefCell, io};
use zstd::bulk::{Compressor, Decompressor};
use zstd::zstd_safe::{CParameter, Strategy};

#[derive(Clone, Copy, PartialEq)]
enum Search {
    Default,
    Numeric,
    Text,
    TextTail,
    Multibyte,
}

type EncoderSlot = Option<((i32, Search), Compressor<'static>)>;

thread_local! {
    static ENCODER: RefCell<EncoderSlot> = const { RefCell::new(None) };
    // Обычный и преобразованный блоки кодируются подряд. Общий слот
    // заставлял бы каждый раз заново выделять обе таблицы поиска.
    static X86: RefCell<Option<Compressor<'static>>> = const { RefCell::new(None) };
    static DECODER: RefCell<Option<Decompressor<'static>>> = const { RefCell::new(None) };
}

/// Сжимает нормализованные адреса x86. Четыре байта соответствуют
/// операнду перехода, короткий поиск ограничивает цену частых совпадений.
pub(super) fn compress_x86(src: &[u8]) -> io::Result<Vec<u8>> {
    X86.with_borrow_mut(|slot| {
        let encoder = match slot {
            Some(encoder) => encoder,
            None => {
                let mut encoder = Compressor::new(9)?;
                encoder.window_log(20)?;
                encoder.include_checksum(true)?;
                encoder.set_parameter(CParameter::MinMatch(4))?;
                // Один шаг упреждения вместо двух оставляет время на проверку
                // большего числа переходов с одинаковыми младшими байтами.
                encoder.set_parameter(CParameter::Strategy(Strategy::ZSTD_lazy))?;
                encoder.set_parameter(CParameter::SearchLog(6))?;
                // Ограничиваем обе таблицы, сохраняя окно 1 МиБ. При поиске
                // по строкам Zstandard не использует отдельную цепочку.
                encoder.set_parameter(CParameter::HashLog(19))?;
                encoder.set_parameter(CParameter::ChainLog(17))?;
                slot.insert(encoder)
            }
        };
        encoder.compress(src)
    })
}

/// Выбирает более глубокий поиск для прозы и исходников. Проверяем
/// участки по всей длине, допуская заголовки файлов между текстами.
fn text_search(src: &[u8]) -> Search {
    if src.len() < 64 << 10 {
        return Search::Default;
    }
    let mut hits = 0;
    let mut multibyte = 0;
    for part in src.chunks_exact(src.len() / 16) {
        let sample = &part[..256];
        if sample.contains(&b'\n')
            && sample.contains(&b' ')
            && !sample.iter().any(|&b| b < 9 || (14..32).contains(&b))
            && sample
                .iter()
                .filter(|b| b.is_ascii_alphabetic() || !b.is_ascii())
                .count()
                >= 64
        {
            hits += 1;
            multibyte += usize::from(sample.iter().filter(|b| !b.is_ascii()).count() >= 64);
        }
    }
    if hits < 10 {
        Search::Default
    } else if multibyte >= 8 {
        Search::Multibyte
    } else {
        Search::Text
    }
}

/// В строках с большим количеством чисел короткие совпадения часто
/// вытесняют повторяющиеся поля. Проверяем несколько участков по всему блоку.
fn numeric_rows(src: &[u8]) -> bool {
    if src.len() < 64 * 1024 {
        return false;
    }
    let mut hits = 0;
    for part in src.chunks_exact(src.len() / 16) {
        let sample = &part[..512];
        if sample.contains(&b'\n')
            && sample
                .iter()
                .all(|b| b.is_ascii_graphic() || b.is_ascii_whitespace())
            && sample.iter().filter(|b| b.is_ascii_digit()).count() >= 96
        {
            hits += 1;
        }
    }
    // В колонках ZYL до четверти выборок могут занять имена и атрибуты
    // Windows. Для выбора режима достаточно трёх четвертей числовых строк.
    hits >= 12
}

/// Кодирует один блок с известной длиной и контрольной суммой.
pub(super) fn compress(src: &[u8], level: i32) -> io::Result<Vec<u8>> {
    let search = if level == 5 && numeric_rows(src) {
        Search::Numeric
    } else if level == 6 && crate::backends::forced().is_none() {
        text_search(src)
    } else {
        Search::Default
    };
    compress_with(src, level, search)
}

/// Углубляет поиск только в коротком текстовом остатке группы блоков.
pub(super) fn text_tail(src: &[u8]) -> Option<io::Result<Vec<u8>>> {
    (text_search(src) == Search::Text).then(|| compress_with(src, 6, Search::TextTail))
}

fn compress_with(src: &[u8], level: i32, search: Search) -> io::Result<Vec<u8>> {
    let key = (level, search);
    ENCODER.with_borrow_mut(|slot| {
        if let Some((current, encoder)) = slot {
            if *current == key {
                return encoder.compress(src);
            }
        }
        let mut encoder = Compressor::new(level)?;
        encoder.window_log(20)?;
        match search {
            Search::Numeric => encoder.set_parameter(CParameter::MinMatch(6))?,
            Search::TextTail => {
                // На Windows второй шаг упреждения давал лишь десятки байтов
                // экономии и задерживал завершение группы коротких файлов.
                let strategy = if cfg!(windows) {
                    Strategy::ZSTD_lazy
                } else {
                    Strategy::ZSTD_lazy2
                };
                encoder.set_parameter(CParameter::Strategy(strategy))?;
                encoder.set_parameter(CParameter::MinMatch(4))?;
                encoder.set_parameter(CParameter::SearchLog(6))?;
            }
            Search::Text | Search::Multibyte => {
                // Более длинный ключ исключает короткие совпадения
                // отступов и освобождает время для поиска длинных повторов.
                let strategy = if search == Search::Multibyte {
                    Strategy::ZSTD_greedy
                } else {
                    Strategy::ZSTD_lazy
                };
                encoder.set_parameter(CParameter::Strategy(strategy))?;
                encoder.set_parameter(CParameter::MinMatch(6))?;
                encoder.set_parameter(CParameter::SearchLog(5))?;
            }
            Search::Default => {}
        }
        encoder.include_checksum(true)?;
        let output = encoder.compress(src)?;
        *slot = Some((key, encoder));
        Ok(output)
    })
}

/// Только у односегментного кадра размер содержимого ограничивает и окно.
/// Для старых, составных и неизвестных кадров остаётся потоковая проверка.
pub(super) fn single_frame(src: &[u8], size: usize) -> bool {
    src.starts_with(&super::MAGIC.to_le_bytes())
        && src.get(4).is_some_and(|flags| flags & 0x20 != 0)
        && zstd::zstd_safe::get_frame_content_size(src).ok() == Some(Some(size as u64))
        && zstd::zstd_safe::find_frame_compressed_size(src) == Ok(src.len())
}

/// Распаковывает проверенный кадр в ограниченный выходной буфер.
pub(super) fn decompress(src: &[u8], size: usize) -> io::Result<Vec<u8>> {
    DECODER.with_borrow_mut(|slot| {
        let decoder = match slot {
            Some(decoder) => decoder,
            None => slot.insert(Decompressor::new()?),
        };
        let out = decoder.decompress(src, size)?;
        if out.len() != size {
            return Err(super::invalid());
        }
        Ok(out)
    })
}
