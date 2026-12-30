//! Векторный поиск несовпадений для словаря DEFLATE/LZMA и переходов BCJ.
//! Обрабатываем только полные окна. Короткий хвост остаётся у вызывающего кода.

/// Возвращает длину проверенного совпадающего префикса или позицию первого
/// различия. При отсутствии SIMD вызывающий продолжает с нулевого смещения.
#[inline]
pub(super) fn prefix(a: &[u8], b: &[u8]) -> usize {
    #[cfg(target_arch = "x86_64")]
    if std::is_x86_feature_detected!("avx2") {
        // SAFETY: поддержка AVX2 проверена при входе.
        return unsafe { avx_prefix(a, b) };
    }
    #[cfg(target_arch = "aarch64")]
    if std::arch::is_aarch64_feature_detected!("neon") {
        // SAFETY: поддержка NEON проверена при входе.
        return unsafe { neon_prefix(a, b) };
    }
    0
}

#[cfg(target_arch = "x86_64")]
#[target_feature(enable = "avx2")]
unsafe fn avx_prefix(a: &[u8], b: &[u8]) -> usize {
    use std::arch::x86_64::*;
    let mut n = 0;
    for (x, y) in a.as_chunks::<32>().0.iter().zip(b.as_chunks::<32>().0) {
        // SAFETY: обе загрузки читают ровно 32 байта без требований к выравниванию.
        let equal = unsafe {
            _mm256_cmpeq_epi8(
                _mm256_loadu_si256(x.as_ptr().cast()),
                _mm256_loadu_si256(y.as_ptr().cast()),
            )
        };
        let mask: u32;
        // SAFETY: регистровая инструкция без побочных эффектов.
        unsafe {
            std::arch::asm!(
                "vpmovmskb {mask:e}, {equal}",
                mask=out(reg) mask, equal=in(ymm_reg) equal,
                options(pure,nomem,nostack,preserves_flags)
            );
        }
        if mask != u32::MAX {
            return n + mask.trailing_ones() as usize;
        }
        n += 32;
    }
    n
}

#[cfg(target_arch = "aarch64")]
#[target_feature(enable = "neon")]
unsafe fn neon_prefix(a: &[u8], b: &[u8]) -> usize {
    use std::arch::aarch64::*;
    let mut n = 0;
    for (x, y) in a.as_chunks::<32>().0.iter().zip(b.as_chunks::<32>().0) {
        // SAFETY: vld1q_u8_x2 читает две полные половины окна.
        let (x, y) = unsafe { (vld1q_u8_x2(x.as_ptr()), vld1q_u8_x2(y.as_ptr())) };
        if vmaxvq_u8(vorrq_u8(veorq_u8(x.0, y.0), veorq_u8(x.1, y.1))) != 0 {
            break;
        }
        n += 32;
    }
    n
}

/// Число позиций без E8/E9 в начале полного окна BCJ. При наличии
/// кандидата оставляем его обработку исходному автомату перекрытий.
#[inline]
pub(super) fn skip(window: &[u8; 32]) -> usize {
    #[cfg(target_arch = "x86_64")]
    {
        use std::arch::x86_64::*;
        // SAFETY: SSE2 входит в x86-64. Оба чтения ограничены окном.
        unsafe {
            let is_branch = |v| {
                _mm_cmpeq_epi8(
                    _mm_or_si128(v, _mm_set1_epi8(1)),
                    _mm_set1_epi8(0xe9u8 as i8),
                )
            };
            let lo = _mm_movemask_epi8(is_branch(_mm_loadu_si128(window.as_ptr().cast())));
            let hi = _mm_movemask_epi8(is_branch(_mm_loadu_si128(window[16..].as_ptr().cast())));
            (lo | (hi << 16)).trailing_zeros() as usize
        }
    }
    #[cfg(target_arch = "aarch64")]
    {
        use std::arch::aarch64::*;
        if !std::arch::is_aarch64_feature_detected!("neon") {
            return 0;
        }
        // SAFETY: NEON доступен, окно содержит 32 байта.
        unsafe {
            let x = vld1q_u8_x2(window.as_ptr());
            let hit = |v| vceqq_u8(vorrq_u8(v, vdupq_n_u8(1)), vdupq_n_u8(0xe9));
            if vmaxvq_u8(vorrq_u8(hit(x.0), hit(x.1))) == 0 {
                32
            } else {
                0
            }
        }
    }
    #[cfg(not(any(target_arch = "x86_64", target_arch = "aarch64")))]
    {
        let _ = window;
        0
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn offsets_and_unaligned_windows() {
        for i in 0..=273 {
            let mut data = [0; 275];
            data[i + 1] = 0xe9;
            let n = prefix(&data[1..274], &[0; 273]);
            assert!(n <= i);
            let mut both = [0; 549];
            both[..275].copy_from_slice(&data);
            assert_eq!(super::super::matches::common(&both, 1, 276, 273), i);
            for code in [0xe8, 0xe9] {
                data[i + 1] = code;
                let k = skip(data[1..].first_chunk().unwrap());
                assert!(k <= i.min(32));
            }
        }
    }
}
