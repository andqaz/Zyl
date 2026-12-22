//! Кодирование последовательностей LZ4 и восстановление ссылок с перекрытием.
//! Используется для блоков ZYL, оценки двоичных данных и потоков TAR.LZ4.
use super::invalid;
use std::io;

fn length(src: &mut &[u8], prefix: u8) -> io::Result<usize> {
    let mut n = prefix as usize;
    if n == 15 {
        loop {
            let (&v, rest) = src.split_first().ok_or_else(invalid)?;
            *src = rest;
            n = n.checked_add(v as usize).ok_or_else(invalid)?;
            if v != 255 {
                break;
            }
        }
    }
    Ok(n)
}
pub(super) fn decode(mut src: &[u8], out: &mut Vec<u8>, limit: usize) -> io::Result<()> {
    let start = out.len();
    let end = start.checked_add(limit).ok_or_else(invalid)?;
    loop {
        let (&token, rest) = src.split_first().ok_or_else(invalid)?;
        src = rest;
        let n = length(&mut src, token >> 4)?;
        if n > src.len() || n > end - out.len() {
            return Err(invalid());
        }
        out.extend_from_slice(&src[..n]);
        src = &src[n..];
        if src.is_empty() {
            return Ok(());
        }
        if src.len() < 2 {
            return Err(invalid());
        }
        let distance = u16::from_le_bytes([src[0], src[1]]) as usize;
        src = &src[2..];
        let count = length(&mut src, token & 15)?
            .checked_add(4)
            .ok_or_else(invalid)?;
        if distance == 0 || distance > out.len() || count > end - out.len() {
            return Err(invalid());
        }
        let from = out.len() - distance;
        if distance == 1 {
            out.resize(out.len() + count, out[from]);
            continue;
        }
        let mut left = count;
        while left > 0 {
            let part = left.min(out.len() - from);
            out.extend_from_within(from..from + part);
            left -= part;
        }
    }
}
/// Декодирует блок ZYL в пределах объявленного размера.
pub fn decompress(src: &[u8], size: usize) -> io::Result<Vec<u8>> {
    let mut out = Vec::new();
    decode(src, &mut out, size)?;
    if out.len() != size {
        return Err(invalid());
    }
    Ok(out)
}
fn extra(out: &mut Vec<u8>, len: usize) {
    if len < 15 {
        return;
    }
    let mut n = len - 15;
    while n >= 255 {
        out.push(255);
        n -= 255
    }
    out.push(n as u8)
}
fn key(src: &[u8], i: usize, bits: u32) -> usize {
    let v = u32::from_le_bytes([src[i], src[i + 1], src[i + 2], src[i + 3]]);
    (v.wrapping_mul(2654435761) >> (32 - bits)) as usize
}
/// Переиспользует таблицу при последовательной записи блоков одного кадра.
#[derive(Default)]
pub(super) struct Encoder {
    table: Vec<u32>,
}
impl Encoder {
    pub(super) fn encode(&mut self, src: &[u8], out: &mut Vec<u8>) {
        out.clear();
        let bits = src.len().next_power_of_two().trailing_zeros().clamp(10, 16);
        self.table.resize(1 << bits, 0);
        self.table.fill(0);
        let (mut anchor, mut i) = (0, 0);
        let mut missed = 0usize;
        // Последние пять байтов и последние двенадцать позиций начала
        // совпадения зарезервированы для совместимых быстрых декодеров.
        while i + 12 <= src.len() {
            let slot = &mut self.table[key(src, i, bits)];
            let prev = std::mem::replace(slot, i as u32 + 1) as usize;
            if prev == 0 || i + 1 - prev > 65535 || src[prev - 1..prev + 3] != src[i..i + 4] {
                missed += 1;
                i += 1 + (missed >> 6);
                continue;
            }
            missed = 0;
            let mut p = prev - 1;
            while i > anchor && p > 0 && src[i - 1] == src[p - 1] {
                i -= 1;
                p -= 1
            }
            let distance = i - p;
            let mut stop = i + 4;
            while stop + 13 <= src.len()
                && src[stop..stop + 8] == src[stop - distance..stop - distance + 8]
            {
                stop += 8
            }
            while stop + 5 < src.len() && src[stop] == src[stop - distance] {
                stop += 1
            }
            let lits = i - anchor;
            let m = stop - i - 4;
            out.push(((lits.min(15) << 4) | m.min(15)) as u8);
            extra(out, lits);
            out.extend_from_slice(&src[anchor..i]);
            out.extend_from_slice(&(distance as u16).to_le_bytes());
            extra(out, m);
            i = stop;
            anchor = i;
            self.table[key(src, i - 2, bits)] = i as u32 - 1;
        }
        let n = src.len() - anchor;
        out.push((n.min(15) << 4) as u8);
        extra(out, n);
        out.extend_from_slice(&src[anchor..]);
    }
}
/// Вычисляет объём представления небольшого блока для выбора предобработки ZYL.
pub fn cost(src: &[u8]) -> usize {
    let mut out = Vec::new();
    Encoder::default().encode(src, &mut out);
    out.len()
}
