//! Свёртка CRC-32 IEEE по восьми независимым 128-битным дорожкам.
//! Передаёт хвост переносимому алгоритму с тем же промежуточным остатком.
use super::x86::{combine, factor};
use std::arch::x86_64::*;

/// Обрабатывает не менее 128 байт. Вызывающий проверяет AVX2, VPCLMULQDQ и PCLMULQDQ.
#[target_feature(enable = "avx2,vpclmulqdq,pclmulqdq")]
pub(super) unsafe fn update(state: u32, bytes: &[u8]) -> u32 {
    let (groups, tail) = bytes.as_chunks::<128>();
    let k = _mm256_broadcastsi128_si256(_mm_set_epi64x(
        const { factor(1023) },
        const { factor(1087) },
    ));
    let first = &groups[0];
    let mut lanes: [__m256i; 4] = std::array::from_fn(|i| {
        // SAFETY: четыре непересекающихся окна внутри группы из 128 байт.
        unsafe { _mm256_loadu_si256(first.as_ptr().add(i * 32).cast()) }
    });
    lanes[0] = _mm256_xor_si256(
        lanes[0],
        _mm256_set_epi32(0, 0, 0, 0, 0, 0, 0, state as i32),
    );
    for group in &groups[1..] {
        for (i, lane) in lanes.iter_mut().enumerate() {
            // SAFETY: i < 4 и чтение не требует выравнивания.
            let next = unsafe { _mm256_loadu_si256(group.as_ptr().add(i * 32).cast()) };
            let lo = _mm256_clmulepi64_epi128::<0>(*lane, k);
            let hi = _mm256_clmulepi64_epi128::<17>(*lane, k);
            *lane = _mm256_xor_si256(next, _mm256_xor_si256(lo, hi));
        }
    }
    // Сначала сводим половины по 64 байта, затем соседние пары.
    let half =
        _mm256_broadcastsi128_si256(_mm_set_epi64x(const { factor(511) }, const { factor(575) }));
    let pair =
        _mm256_broadcastsi128_si256(_mm_set_epi64x(const { factor(255) }, const { factor(319) }));
    let fold = |a, b, k| {
        _mm256_xor_si256(
            b,
            _mm256_xor_si256(
                _mm256_clmulepi64_epi128::<0>(a, k),
                _mm256_clmulepi64_epi128::<17>(a, k),
            ),
        )
    };
    let last = fold(
        fold(lanes[0], lanes[2], half),
        fold(lanes[1], lanes[3], half),
        pair,
    );
    let small = _mm_set_epi64x(const { factor(127) }, const { factor(191) });
    let folded = combine(
        _mm256_castsi256_si128(last),
        small,
        _mm256_extracti128_si256::<1>(last),
    );
    // SAFETY: любое значение регистра представимо массивом той же длины.
    let block: [u8; 16] = unsafe { std::mem::transmute(folded) };
    let state = super::portable(0, &block);
    if tail.len() >= 64 {
        super::x86::update(state, tail)
    } else {
        super::portable(state, tail)
    }
}
