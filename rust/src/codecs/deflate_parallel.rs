//! Параллельное кодирование независимых словарей ZIP в общем пуле Rayon.
//! При слиянии восстанавливает выравнивание Stored без добавления блоков
//! и сохраняет побитовую совместимость с последовательным писателем.
use super::{STREAM_CHUNK, Writer, append};
use rayon::prelude::*;
use std::io;

fn merge(out: &mut Writer, part: Writer) {
    let prefix = part
        .first_alignment
        .unwrap_or(part.bytes.len() * 8 + part.count);
    let bytes = prefix / 8;
    let tail = prefix % 8;
    if out.count == 0 {
        out.bytes.extend_from_slice(&part.bytes[..bytes]);
    } else {
        // Сдвигаем целые слова, сохраняя остаток на границе частей.
        let (words, rest) = part.bytes[..bytes].as_chunks::<8>();
        for word in words {
            let value = u64::from_le_bytes(*word);
            out.bytes
                .extend_from_slice(&((value << out.count) | out.pending as u64).to_le_bytes());
            out.pending = (value >> (64 - out.count)) as usize;
        }
        for &byte in rest {
            out.put(byte as usize, 8);
        }
    }
    if tail != 0 {
        let bits = part.bytes.get(bytes).map_or(part.pending, |&b| b as usize);
        out.put(bits & ((1 << tail) - 1), tail);
    }
    if part.first_alignment.is_some() {
        out.align();
        out.bytes
            .extend_from_slice(&part.bytes[prefix.div_ceil(8)..]);
        out.put(part.pending, part.count);
    }
}

/// Возвращает один поток Deflate. Отмена прерывает обработку до публикации ZIP.
pub(super) fn encode(data: &[u8], level: u32) -> io::Result<Vec<u8>> {
    let mut out = Writer::default();
    append_batch(&mut out, data, level, true)?;
    out.align();
    Ok(out.bytes)
}

// Входной буфер доступен до завершения всех работников этой порции.
// Неполный байт и выравнивание сохранены между порциями в общем Writer.
pub(super) fn append_batch(
    out: &mut Writer,
    data: &[u8],
    level: u32,
    last: bool,
) -> io::Result<()> {
    let count = data.len().div_ceil(STREAM_CHUNK);
    let parts = data
        .par_chunks(STREAM_CHUNK)
        .enumerate()
        .map(|(i, chunk)| {
            crate::checkpoint()?;
            // Порция ограничена одним словарём. Для двоичных данных
            // заранее оставляем место под первые блоки без серии расширений.
            let mut part = Writer {
                bytes: Vec::with_capacity(chunk.len() / 2),
                ..Writer::default()
            };
            append(&mut part, chunk, level, last && i + 1 == count);
            Ok(part)
        })
        .collect::<io::Result<Vec<_>>>()?;
    let mut parts = parts.into_iter();
    let first = usize::from(out.bytes.is_empty() && out.count == 0);
    if first != 0 {
        *out = parts.next().ok_or(io::ErrorKind::InvalidInput)?;
    }
    out.bytes
        .reserve_exact(parts.as_slice().iter().map(|p| p.bytes.len() + 1).sum());
    for (i, (part, chunk)) in parts.zip(data.chunks(STREAM_CHUNK).skip(first)).enumerate() {
        crate::checkpoint()?;
        if out.count != 0 && part.alignment_sensitive {
            // При разнице менее байта выбор Stored зависит от предыдущей порции.
            append(out, chunk, level, last && first + i + 1 == count);
        } else {
            merge(out, part);
        }
    }
    Ok(())
}

/// Кодирует начало PE штатными блоками без BFINAL, последний словарь —
/// независимым DEFLATE. Отмена прерывает сборку, отказ ускорителя возвращает None.
#[cfg(feature = "native-deflate")]
pub(super) fn executable(data: &[u8]) -> io::Result<Option<Vec<u8>>> {
    // Остаток от деления на размер порции может быть всего в несколько байт.
    // Для окупаемости второго кодера выделяем ему не меньше половины порции.
    let tail_len = (data.len() % STREAM_CHUNK).max(STREAM_CHUNK / 2);
    let (prefix, tail) = data.split_at(data.len() - tail_len);
    let encode_prefix = || {
        let mut out = Writer::default();
        if cfg!(windows) && prefix.len() <= STREAM_CHUNK {
            // Для единственной порции не нужны повторное планирование
            // в Rayon и промежуточный список частей перед объединением.
            crate::checkpoint()?;
            out.bytes.reserve(data.len() / 2);
            append(&mut out, prefix, 5, false);
        } else {
            append_batch(&mut out, prefix, 5, false)?;
        }
        Ok::<_, io::Error>(out)
    };
    let encode_tail = || crate::native_deflate::executable_tail(tail);
    let (head, suffix) = if cfg!(windows) {
        // На широком пуле NTFS раньше начинаем последовательную часть.
        // Параллельное начало файла доступно остальным работникам.
        let (suffix, head) = rayon::join(encode_tail, encode_prefix);
        (head, suffix)
    } else {
        rayon::join(encode_prefix, encode_tail)
    };
    let mut out = head?;
    crate::checkpoint()?;
    let Some(bytes) = suffix else { return Ok(None) };
    // Stored с LEN=0 и NLEN=0xffff выравнивает начало последнего
    // словаря по байту. Просто дописать нулевые биты между блоками нельзя.
    if out.count != 0 {
        out.put(0, 3);
        out.align();
        out.bytes.extend_from_slice(&[0, 0, 255, 255]);
    }
    out.bytes.extend_from_slice(&bytes);
    Ok(Some(out.bytes))
}

#[cfg(test)]
mod tests {
    use super::{Writer, merge};

    #[cfg(feature = "native-deflate")]
    #[test]
    fn executable_tail_roundtrips_at_dictionary_boundaries() -> std::io::Result<()> {
        use super::STREAM_CHUNK;
        use std::io::Read;
        // В одном потоке чередуются блоки Stored, длинные повторы и код.
        let mut data = vec![0u8; 3 * STREAM_CHUNK + 1];
        let mut state = 0x1234abcd_u32;
        for (i, byte) in data.iter_mut().enumerate() {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            *byte = if i / 65536 % 3 == 0 {
                state as u8
            } else {
                (i % 97) as u8
            };
        }
        data[..2].copy_from_slice(b"MZ");
        for size in [
            STREAM_CHUNK + 1,
            STREAM_CHUNK * 3 / 2,
            STREAM_CHUNK * 2 - 1,
            STREAM_CHUNK * 2,
            data.len(),
        ] {
            let src = &data[..size];
            let encoded = super::executable(src)?.expect("native DEFLATE unavailable");
            let mut restored = Vec::new();
            crate::bufread::DeflateDecoder::new(encoded.as_slice()).read_to_end(&mut restored)?;
            assert!(restored == src, "size {size}");
        }
        Ok(())
    }

    #[test]
    fn word_merge_preserves_all_bit_offsets() {
        for shift in 0..8 {
            for count in 0..32 {
                for tail in 0..8 {
                    let mut expected = Writer::default();
                    let mut out = Writer::default();
                    let mut part = Writer::default();
                    expected.put((1 << shift) - 1, shift);
                    out.put((1 << shift) - 1, shift);
                    for dst in [&mut expected, &mut part] {
                        for i in 0..count {
                            dst.put((i * 79 + 51) & 255, 8);
                        }
                        dst.put((1 << tail) - 1, tail);
                    }
                    merge(&mut out, part);
                    assert_eq!(out.bytes, expected.bytes);
                    assert_eq!((out.pending, out.count), (expected.pending, expected.count));
                }
            }
        }
    }
}
