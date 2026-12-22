//! Потоковое разделение x86-кода для BCJ2. Основной поток сразу поступает
//! в LZMA2, три боковых потока после порога памяти уходят во временные файлы.
//! Смещения отсчитываются от конца инструкции по модулю 2^32.
use super::range::{Encoder, Range};
use std::io::{self, Read, Seek, Write};
use tempfile::SpooledTempFile;

/// Длины до сжатия и перемотанные потоки CALL, JMP и диапазонных решений.
pub struct BranchStreams {
    pub main: u64,
    pub total: u64,
    pub side: [SpooledTempFile; 3],
}

/// Разделяет блок длины size. Ошибка чтения, изменения размера или записи
/// прерывает создание архива. Владение временными потоками получает вызывающий код.
pub fn split_branches(
    mut input: impl Read,
    mut main: impl Write,
    size: u64,
) -> io::Result<BranchStreams> {
    let mut side =
        std::array::from_fn::<_, 3, _>(|_| io::BufWriter::new(tempfile::spooled_tempfile(1 << 20)));
    let mut range = Encoder::new();
    let mut probs = [1024; 258];
    let mut buf = vec![0; 65536 + 4];
    let mut carry = 0;
    let mut previous = 0;
    let mut pos = 0u64;
    let mut written = 0u64;
    loop {
        crate::checkpoint()?;
        let read = input.read(&mut buf[carry..])?;
        let n = carry + read;
        let mut start = 0;
        let mut i = 0;
        while i < n && (read == 0 || i + 5 <= n) {
            let byte = buf[i];
            let index = match byte {
                0xe8 => Some(2 + previous as usize),
                0xe9 => Some(1),
                0x80..=0x8f if previous == 0x0f => Some(0),
                _ => None,
            };
            previous = byte;
            i += 1;
            let Some(index) = index else { continue };
            let address = buf[i..n]
                .first_chunk::<4>()
                .map(|bytes| {
                    let pc = pos + i as u64 + 4;
                    let delta = i32::from_le_bytes(*bytes);
                    (pc, delta)
                })
                .filter(|&(pc, delta)| {
                    // Не преобразуем случайные числа из таблиц и сжатых ресурсов.
                    delta.unsigned_abs() < (1 << 26)
                        && pc.wrapping_add_signed(i64::from(delta)) < size
                });
            range
                .bit(&mut probs[index], address.is_some() as u32)
                .map_err(io::Error::other)?;
            if let Some((pc, delta)) = address {
                main.write_all(&buf[start..i])?;
                written += (i - start) as u64;
                let target = (pc as u32).wrapping_add_signed(delta);
                side[usize::from(index < 2)].write_all(&target.to_be_bytes())?;
                i += 4;
                previous = buf[i - 1];
                start = i;
            }
        }
        main.write_all(&buf[start..i])?;
        written += (i - start) as u64;
        pos += i as u64;
        if read == 0 {
            break;
        }
        if pos > size {
            return Err(io::Error::new(
                io::ErrorKind::InvalidData,
                "BCJ2 source grew",
            ));
        }
        range.drain(&mut side[2])?;
        buf.copy_within(i..n, 0);
        carry = n - i;
    }
    if pos != size {
        return Err(io::Error::new(
            io::ErrorKind::InvalidData,
            "BCJ2 source changed",
        ));
    }
    side[2].write_all(&range.finish())?;
    let [calls, jumps, control] = side.map(|w| w.into_inner().map_err(|e| e.into_error()));
    let mut side = [calls?, jumps?, control?];
    for stream in &mut side {
        stream.rewind()?
    }
    Ok(BranchStreams {
        main: written,
        total: pos,
        side,
    })
}
