//! Разбирает границы независимых секций LZMA2 для небольших Solid-блоков 7z.
//! Декодирует только потоки со сбросом словаря, остальные оставляет
//! обычному потоковому декодеру. Размер выхода задаёт контейнер.
use super::Lzma2Reader;
use rayon::prelude::*;
use std::io::{self, Read};

fn sections(mut input: &[u8], expected: usize) -> Option<Vec<(&[u8], usize)>> {
    let mut parts = Vec::new();
    let mut start = input;
    let mut size = 0;
    let mut remaining = expected;
    loop {
        let tag = *input.first()?;
        if tag == 0 {
            if input.len() != 1 || remaining != 0 || parts.is_empty() || size == 0 {
                return None;
            }
            parts.push((&start[..start.len() - 1], size));
            return Some(parts);
        }
        let reset = tag == 1 || tag >= 0xe0;
        if size == 0 && !reset {
            return None;
        }
        if reset && size >= 1 << 20 && parts.len() < 7 {
            parts.push((&start[..start.len() - input.len()], size));
            start = input;
            size = 0;
        }
        let low = usize::from(u16::from_be_bytes([*input.get(1)?, *input.get(2)?])) + 1;
        let (raw, used) = match tag {
            1 | 2 => (low, 3 + low),
            0x80..=0xff => {
                let packed = u16::from_be_bytes([*input.get(3)?, *input.get(4)?]);
                (
                    low + (usize::from(tag & 31) << 16),
                    6 + usize::from(tag >= 0xc0) + usize::from(packed),
                )
            }
            _ => return None,
        };
        remaining = remaining.checked_sub(raw)?;
        size += raw;
        input = input.get(used..)?;
    }
}

impl Lzma2Reader<&[u8]> {
    /// Возвращает байты независимых секций или None для последовательного чтения.
    /// Ошибки декодера и отмена операции передаются без повторной распаковки.
    pub fn independent_sections(
        input: &[u8],
        dict: u32,
        expected: usize,
    ) -> io::Result<Option<Vec<u8>>> {
        if expected > 32 << 20 || dict > 1 << 20 {
            return Ok(None);
        }
        let Some(parts) = sections(input, expected) else {
            return Ok(None);
        };
        let mut data = vec![0; expected];
        let mut rest = data.as_mut_slice();
        let mut jobs = Vec::with_capacity(parts.len());
        for (bytes, size) in parts {
            let (out, tail) = rest.split_at_mut(size);
            jobs.push((bytes, out));
            rest = tail;
        }
        jobs.into_par_iter()
            .try_for_each(|(bytes, out)| -> io::Result<()> {
                super::checkpoint()?;
                // Исходный маркер конца общий для всех секций.
                let mut reader = Lzma2Reader::buffered(bytes.chain(&[0][..]), dict)?;
                reader.read_exact(out)?;
                if reader.read(&mut [0])? != 0 || reader.into_parts().1 != bytes.len() + 1 {
                    return Err(io::ErrorKind::InvalidData.into());
                }
                Ok(())
            })?;
        Ok(Some(data))
    }
}
