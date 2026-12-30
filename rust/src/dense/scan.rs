//! Поиск пар байтов для фильтра адресов ZYL. Таблицы по полубайтам
//! позволяют проверять сразу несколько позиций, включая перекрытия.
use super::{CALL, OPCODE, OPERAND, RELATIVE};
use byteorder::{ByteOrder, LittleEndian as Le};

// FF и 89/8B/8D имеют общую маску операнда, но разные полубайты кода.
const FF: u8 = 8;
const fn tables() -> [[u8; 16]; 4] {
    let mut t = [[0; 16]; 4];
    let mut i = 0;
    while i < 256 {
        let op = if i == 255 { FF } else { OPCODE[i] };
        let arg = OPERAND[i] | if OPERAND[i] & RELATIVE != 0 { FF } else { 0 };
        t[0][i & 15] |= op;
        t[1][i >> 4] |= op;
        t[2][i & 15] |= arg;
        t[3][i >> 4] |= arg;
        i += 1;
    }
    t
}
const TABLES: [[u8; 16]; 4] = tables();

#[inline(always)]
fn adjust(b: &mut [u8], i: usize, reverse: bool) -> usize {
    let end = i + if OPCODE[b[i] as usize] == CALL { 5 } else { 6 };
    if end <= b.len() {
        let target = &mut b[end - 4..end];
        let v = Le::read_u32(target);
        if matches!(v >> 24, 0 | 255) {
            let r = if reverse {
                v.wrapping_sub(end as u32)
            } else {
                v.wrapping_add(end as u32)
            };
            Le::write_u32(target, (((r << 7) as i32) >> 7) as u32);
        }
    }
    end
}

#[inline(always)]
fn scan<const N: usize>(b: &mut [u8], reverse: bool, mask: impl Fn(&[u8]) -> u32) -> usize {
    let mut i = 0;
    while i + N + 4 <= b.len() {
        let start = i;
        let mut hits = mask(&b[start..start + N + 1]);
        while hits != 0 {
            let offset = hits.trailing_zeros() as usize;
            i = adjust(b, start + offset, reverse);
            // Внутри изменённого адреса новые инструкции не начинаются.
            hits &= (u32::MAX << offset) << (i - start - offset);
        }
        i = i.max(start + N);
    }
    i
}

#[cfg(target_arch = "x86_64")]
#[target_feature(enable = "avx2")]
unsafe fn avx2(b: &mut [u8], reverse: bool) -> usize {
    use std::arch::x86_64::*;
    // SAFETY: таблицы по 16 байт, scan гарантирует два перекрывающихся
    // окна по 32 байта. Ассемблер читает только регистр маски.
    unsafe {
        let t = TABLES.map(|x| _mm256_broadcastsi128_si256(_mm_loadu_si128(x.as_ptr().cast())));
        let nibble = _mm256_set1_epi8(15);
        let classify = |v, a, h| {
            _mm256_and_si256(
                _mm256_shuffle_epi8(a, _mm256_and_si256(v, nibble)),
                _mm256_shuffle_epi8(h, _mm256_and_si256(_mm256_srli_epi16::<4>(v), nibble)),
            )
        };
        scan::<32>(b, reverse, |s| {
            let x = classify(_mm256_loadu_si256(s.as_ptr().cast()), t[0], t[1]);
            let y = classify(_mm256_loadu_si256(s[1..].as_ptr().cast()), t[2], t[3]);
            let empty = _mm256_cmpeq_epi8(_mm256_and_si256(x, y), _mm256_setzero_si256());
            let bits: u32;
            std::arch::asm!("vpmovmskb {bits:e}, {empty}", bits=out(reg) bits, empty=in(ymm_reg) empty, options(pure,nomem,nostack,preserves_flags));
            !bits
        })
    }
}

#[cfg(all(target_arch = "aarch64", target_endian = "little"))]
#[target_feature(enable = "neon")]
unsafe fn neon(b: &mut [u8], reverse: bool) -> usize {
    use std::arch::aarch64::*;
    // SAFETY: scan предоставляет 17 байт, таблицы и веса по 16 байт.
    unsafe {
        let t = TABLES.map(|x| vld1q_u8(x.as_ptr()));
        let bits = vld1q_u8([1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128].as_ptr());
        let classify = |v, a, h| {
            vandq_u8(
                vqtbl1q_u8(a, vandq_u8(v, vdupq_n_u8(15))),
                vqtbl1q_u8(h, vshrq_n_u8::<4>(v)),
            )
        };
        scan::<16>(b, reverse, |s| {
            let x = classify(vld1q_u8(s.as_ptr()), t[0], t[1]);
            let y = classify(vld1q_u8(s[1..].as_ptr()), t[2], t[3]);
            let mask = vandq_u8(vtstq_u8(x, y), bits);
            vaddv_u8(vget_low_u8(mask)) as u32 | ((vaddv_u8(vget_high_u8(mask)) as u32) << 8)
        })
    }
}

/// Применяет обратимый фильтр к блоку, оставляя неполный хвост скалярному коду.
pub(super) fn transform(b: &mut [u8], reverse: bool) {
    #[cfg(target_arch = "x86_64")]
    if std::is_x86_feature_detected!("avx2") {
        // SAFETY: процессор и ОС поддерживают AVX2.
        let i = unsafe { avx2(b, reverse) };
        return scalar(b, reverse, i);
    }
    #[cfg(all(target_arch = "aarch64", target_endian = "little"))]
    if std::arch::is_aarch64_feature_detected!("neon") {
        // SAFETY: проверена поддержка NEON.
        let i = unsafe { neon(b, reverse) };
        return scalar(b, reverse, i);
    }
    scalar(b, reverse, 0)
}

fn scalar(b: &mut [u8], reverse: bool, mut i: usize) {
    while i + 5 <= b.len() {
        if OPCODE[b[i] as usize] & OPERAND[b[i + 1] as usize] != 0 {
            i = adjust(b, i, reverse);
        } else {
            i += 1;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn masks_and_overlaps() {
        for x in 0..256 {
            for y in 0..256 {
                let mask =
                    TABLES[0][x & 15] & TABLES[1][x >> 4] & TABLES[2][y & 15] & TABLES[3][y >> 4];
                assert_eq!(mask != 0, OPCODE[x] & OPERAND[y] != 0);
            }
        }
        for len in 0..512 {
            let input: Vec<_> = (0..len)
                .map(|i| {
                    [
                        0xe8, 0x89, 5, 0xff, 0x0f, 0x82, 0xe9, 0, 0x8d, 0x45, 0, 0xff, 5,
                    ][(i + len) % 13]
                })
                .collect();
            for reverse in [false, true] {
                let mut a = input.clone();
                let mut b = input.clone();
                scalar(&mut a, reverse, 0);
                transform(&mut b, reverse);
                assert_eq!(a, b);
            }
        }
    }
}
