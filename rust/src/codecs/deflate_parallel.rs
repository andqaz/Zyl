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

#[cfg(test)]
mod tests {
    use super::{Writer, merge};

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
