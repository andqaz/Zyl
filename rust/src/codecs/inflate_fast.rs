//! Декодирование полных символов Deflate из доступного буфера без чтения
//! за границу потока. Короткий хвост и конец блока обрабатывает основной декодер.
use super::{BASE_MASK, Bits, DBITS, DISTANCE, MATCH_TAG, Tree, copy_match};
use anyhow::{Result, ensure};

// База и число добавочных битов доступны за одно обращение.
const fn fields<const N: usize>(base: [usize; N], extra: [usize; N]) -> [u32; N] {
    let mut fields = [0; N];
    let mut i = 0;
    while i < N {
        fields[i] = ((base[i] << 4) | extra[i]) as u32;
        i += 1;
    }
    fields
}
const DISTANCES: [u32; 30] = fields(DISTANCE, DBITS);

#[inline(always)]
fn expand(field: u32, bits: u64, n: &mut usize) -> usize {
    let width = (field & 15) as usize;
    let extra = (bits >> *n) as usize & ((1 << width) - 1);
    *n += width;
    (field >> 4) as usize + extra
}

/// Читает до 48 бит на пару длина/дистанция, сохраняя непрочитанный трейлер.
pub(super) fn decode(
    b: &mut Bits,
    lit: &Tree,
    dist: &Tree,
    out: &mut Vec<u8>,
    limit: usize,
) -> Result<()> {
    #[cfg(target_arch = "x86_64")]
    if std::is_x86_feature_detected!("bmi2") {
        // Проверка выше гарантирует доступность сдвигов BMI2.
        return unsafe { decode_bmi2(b, lit, dist, out, limit) };
    }
    decode_symbols(b, lit, dist, out, limit)
}

#[cfg(target_arch = "x86_64")]
#[target_feature(enable = "bmi2")]
unsafe fn decode_bmi2(
    b: &mut Bits,
    lit: &Tree,
    dist: &Tree,
    out: &mut Vec<u8>,
    limit: usize,
) -> Result<()> {
    decode_symbols(b, lit, dist, out, limit)
}

// Общий цикл встроен в обе версии, чтобы проверка процессора оставалась вне цикла.
#[inline(always)]
fn decode_symbols(
    b: &mut Bits,
    lit: &Tree,
    dist: &Tree,
    out: &mut Vec<u8>,
    limit: usize,
) -> Result<()> {
    let input = b.src.fill_buf()?;
    let mut used = 0;
    let mut available = b.bits;
    let mut bits = u64::from(b.value);
    while out.len() < limit && input.len() - used >= 8 {
        // Перекрывающиеся чтения убирают ветвление по числу битов.
        // Учитываем только полные байты. Старшие биты неполного байта
        // следующая загрузка дополнит из той же позиции входа.
        let word = u64::from_le_bytes(input[used..used + 8].try_into().unwrap());
        bits |= word << available;
        let bytes = (64 - available) / 8;
        used += bytes;
        available += bytes * 8;
        let mut code = lit.lookup[bits as usize & lit.mask] as usize;
        let mut n = code & 15;
        // После литерала декодируем следующий символ из того же слова.
        // Для наибольшей пары длина/дистанция нужны 15 + 5 + 15 + 13 бит.
        if code < 256 << 4 && available >= n + 48 && out.len() + 1 < limit {
            ensure!(n != 0, "invalid DEFLATE code");
            out.push((code >> 4) as u8);
            bits >>= n;
            available -= n;
            code = lit.lookup[bits as usize & lit.mask] as usize;
            n = code & 15;
        }
        let symbol = code >> 4;
        ensure!(n != 0, "invalid DEFLATE code");
        if symbol < 256 {
            out.push(symbol as u8);
        } else if symbol == 256 {
            break;
        } else {
            ensure!(symbol & MATCH_TAG != 0, "reserved DEFLATE code");
            let width = symbol & 7;
            let len = 3 + ((symbol >> 3) & BASE_MASK) + ((bits >> n) as usize & ((1 << width) - 1));
            n += width;
            let offset = dist.lookup[(bits >> n) as usize & dist.mask] as usize;
            let j = offset >> 4;
            ensure!(offset & 15 != 0 && j < 30, "invalid DEFLATE offset");
            n += offset & 15;
            let back = expand(DISTANCES[j], bits, &mut n);
            ensure!(back <= out.len(), "invalid DEFLATE distance");
            // Короткие непересекающиеся ссылки раскрываем одной загрузкой.
            // Запас проверен до записи, поэтому округление не увеличит буфер.
            let pos = out.len();
            if len <= 16 && back >= 16 && out.capacity() - pos >= 16 {
                let start = pos - back;
                let word: [u8; 16] = out[start..start + 16].try_into().unwrap();
                out.extend_from_slice(&word);
                out.truncate(pos + len);
            } else if len <= 8 && back >= 8 && out.capacity() - pos >= 8 {
                let start = pos - back;
                let word: [u8; 8] = out[start..start + 8].try_into().unwrap();
                out.extend_from_slice(&word);
                out.truncate(pos + len);
            } else {
                copy_match(out, back, len);
            }
        }
        available -= n;
        bits >>= n;
    }
    b.bits = available % 8;
    b.value = bits as u32 & ((1 << b.bits) - 1);
    b.src.consume(used - available / 8);
    Ok(())
}
