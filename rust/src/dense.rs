//! Обратимые преобразования плотных блоков. Все входные смещения проверяются до копирования.
use crate::blocks::inflate;
pub(crate) mod records;
use anyhow::{Result, bail, ensure};
use byteorder::{ByteOrder, LittleEndian as Le, ReadBytesExt};

// Сравниваем полный размер кадра вместе с маркером. Обычный кандидат
// остаётся доступным, даже если преобразование не дало выигрыша.
pub(crate) fn choose(data: Vec<u8>, level: i32, mut best: (u8, Vec<u8>)) -> Result<(u8, Vec<u8>)> {
    let frame = zyl_codecs::brotli::compress(&data, level.clamp(1, 11) as u8)?;
    if frame.len() + 1 < best.1.len() {
        let mut candidate = Vec::with_capacity(frame.len() + 1);
        candidate.push(0);
        candidate.extend_from_slice(&frame);
        best = (5, candidate);
    }
    // Фильтр адресов имеет смысл только при заметной доле переходов.
    let calls = memchr::memchr2_iter(0xe8, 0xe9, &data)
        .filter(|&i| matches!(data.get(i + 4), Some(0 | 255)))
        .take(8)
        .count();
    if calls < 8 {
        return Ok(best);
    }
    machine(data, level, best)
}
pub(crate) fn machine(
    mut data: Vec<u8>,
    level: i32,
    mut best: (u8, Vec<u8>),
) -> Result<(u8, Vec<u8>)> {
    x86(&mut data, false);
    let compressed = zyl_codecs::zst::compress_x86(&data, level + 4)?;
    if compressed.len() + 1 < best.1.len() {
        let mut tagged = vec![3];
        tagged.extend(compressed);
        best = (5, tagged)
    }
    Ok(best)
}
pub(crate) fn restore(mut data: &[u8], n: usize) -> Result<Vec<u8>> {
    let tag = data.read_u8()?;
    match tag {
        0 | 1 => {
            let buf = zyl_codecs::brotli::decompress(data, n)?;
            if tag == 0 {
                ensure!(buf.len() == n);
                Ok(buf)
            } else {
                ensure!(buf.len() < n);
                fields(&buf, n)
            }
        }
        2 => columns(data, n),
        3 => {
            let mut raw = inflate(data, n)?;
            x86(&mut raw, true);
            Ok(raw)
        }
        _ => bail!("unknown dense filter"),
    }
}
// Для двух соседних байтов пересечение масок задаёт длину префикса.
// Таблицы описывают ровно те же три формы, что и фильтр старых архивов.
const CALL: u8 = 1;
const CONDITIONAL: u8 = 2;
const RELATIVE: u8 = 4;
const OPCODE: [u8; 256] = {
    let mut table = [0; 256];
    table[0xe8] = CALL;
    table[0xe9] = CALL;
    table[0x0f] = CONDITIONAL;
    table[0xff] = RELATIVE;
    table[0x8b] = RELATIVE;
    table[0x8d] = RELATIVE;
    table[0x89] = RELATIVE;
    table
};
const OPERAND: [u8; 256] = {
    let mut table = [CALL; 256];
    let mut i = 0;
    while i < 256 {
        if i & 0xf0 == 0x80 {
            table[i] |= CONDITIONAL;
        }
        if i & 0xc7 == 5 {
            table[i] |= RELATIVE;
        }
        i += 1;
    }
    table
};

/// Переводит смещения в нормализованные адреса или восстанавливает их
/// на месте. Даже неподходящий операнд пропускаем целиком для совместимости.
pub(crate) fn x86(b: &mut [u8], reverse: bool) {
    let mut i = 0;
    while i + 5 <= b.len() {
        let kind = OPCODE[b[i] as usize] & OPERAND[b[i + 1] as usize];
        if kind == 0 {
            i += 1;
            continue;
        }
        i += if kind == CALL { 1 } else { 2 };
        if i + 4 > b.len() {
            break;
        }
        let v = Le::read_u32(&b[i..]);
        if matches!(v >> 24, 0 | 255) {
            let pos = (i + 4) as u32;
            let r = if reverse {
                v.wrapping_sub(pos)
            } else {
                v.wrapping_add(pos)
            };
            Le::write_u32(&mut b[i..], (((r << 7) as i32) >> 7) as u32)
        }
        i += 4
    }
}
pub(crate) fn var(src: &mut &[u8]) -> Result<u64> {
    let mut value = 0;
    for shift in (0..64).step_by(7) {
        let b = src.read_u8()?;
        ensure!(shift < 63 || b <= 1);
        value |= ((b & 127) as u64) << shift;
        if b < 128 {
            return Ok(value);
        }
    }
    bail!("invalid integer")
}
fn fields(mut src: &[u8], n: usize) -> Result<Vec<u8>> {
    let mut last = [[0u8; 45]; 2];
    let mut out = Vec::with_capacity(n);
    loop {
        let tag = var(&mut src)?;
        if tag == 0 {
            ensure!(out.len() + src.len() == n);
            out.extend(src);
            return Ok(out);
        }
        let gap = usize::try_from((tag - 1) >> 1)?;
        let kind = ((tag - 1) & 1) as usize;
        let row = &mut last[kind][..[25, 45][kind]];
        ensure!(gap <= src.len() && out.len() + gap + row.len() <= n);
        out.extend(&src[..gap]);
        src = &src[gap..];
        let mask = var(&mut src)?;
        ensure!(mask >> row.len() == 0);
        for (i, b) in row.iter_mut().enumerate() {
            if mask & (1 << i) != 0 {
                *b = src.read_u8()?
            }
        }
        out.extend_from_slice(row)
    }
}
fn columns(mut src: &[u8], n: usize) -> Result<Vec<u8>> {
    let groups = src.read_u16::<Le>()? as usize;
    ensure!(groups > 0 && groups <= n / 200 && groups * 8 < src.len());
    let buf = inflate(&src[groups * 8..], n)?;
    let mut data = buf.as_slice();
    let mut out = Vec::with_capacity(n);
    for _ in 0..groups {
        let start = src.read_u32::<Le>()? as usize;
        let flags = src.read_u16::<Le>()?;
        let w = (flags & 32767) as usize;
        let count = src.read_u16::<Le>()? as usize;
        ensure!(start >= out.len() && start <= n && (25..=4096).contains(&w) && count >= 8);
        let gap = start - out.len();
        ensure!(gap + w * count <= data.len());
        out.extend(&data[..gap]);
        let cols = &data[gap..gap + w * count];
        data = &data[gap + w * count..];
        let mut row = vec![0u8; w];
        for i in 0..count {
            for (j, b) in row.iter_mut().enumerate() {
                *b = b.wrapping_add(cols[j * count + i])
            }
            let tail = flags & 32768 != 0 && row[8] & 128 != 0;
            // В старых Go-архивах направление чтения участвует в разности
            // следующей строки. Снимаем флаг только в выходной копии.
            let offset = out.len();
            out.extend_from_slice(&row);
            if flags & 32768 != 0 {
                out[offset + 8] &= 127;
                let len = usize::try_from(Le::read_u64(&out[offset + 1..]))?;
                ensure!(len <= data.len());
                if tail {
                    let k = data.len() - len;
                    out.extend(&data[k..]);
                    data = &data[..k]
                } else {
                    out.extend(&data[..len]);
                    data = &data[len..]
                }
            }
        }
    }
    out.extend(data);
    ensure!(out.len() == n);
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn x86_prefixes_match_legacy_filter() {
        for opcode in 0..=255u8 {
            for next in 0..=255u8 {
                let legacy = match opcode {
                    0xe8 | 0xe9 => 1,
                    0x0f if next & 0xf0 == 0x80 => 2,
                    0xff | 0x8b | 0x8d | 0x89 if next & 0xc7 == 5 => 2,
                    _ => 0,
                };
                let kind = OPCODE[opcode as usize] & OPERAND[next as usize];
                assert_eq!(
                    legacy,
                    match kind {
                        0 => 0,
                        CALL => 1,
                        _ => 2,
                    }
                );
            }
        }
    }

    #[test]
    fn x86_signed_offsets_and_partial_tails_round_trip() {
        let input = [
            0xe8, 0xfc, 0xff, 0xff, 0xff, 0x0f, 0x81, 0xff, 0xff, 0xff, 0, 0xff, 0x05, 0xe8, 0xe9,
            0x0f, 0x45, 0x8d, 5, 0, 1, 0, 0,
        ];
        for n in 0..=input.len() {
            let mut data = input[..n].to_vec();
            x86(&mut data, false);
            if n >= 5 {
                assert_eq!(&data[..5], &[0xe8, 1, 0, 0, 0]);
            }
            x86(&mut data, true);
            assert_eq!(data, input[..n]);
        }
    }
}
