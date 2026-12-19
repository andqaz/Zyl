//! Систематический код Рида — Соломона ZYLR. Восстанавливает недостающие
//! части интерполяцией по восьми целым фрагментам в поле GF(256).
use super::DATA;
use anyhow::{Context, Result, ensure};

const fn product(mut a: u8, mut b: u8) -> u8 {
    let mut value = 0;
    while b != 0 {
        if b & 1 != 0 {
            value ^= a
        }
        b >>= 1;
        // x^8 + x^4 + x^3 + x^2 + 1
        a = (a << 1) ^ if a & 128 != 0 { 0x1d } else { 0 };
    }
    value
}

fn inverse(value: u8) -> u8 {
    debug_assert_ne!(value, 0);
    let mut base = value;
    let mut result = 1;
    for _ in 0..7 {
        base = product(base, base);
        result = product(result, base);
    }
    result
}

// Координаты 0..7 заняты исходными фрагментами. Остальные точки
// задают контрольные фрагменты, как в предыдущих версиях формата.
fn weights(points: [usize; DATA], target: usize) -> [u8; DATA] {
    std::array::from_fn(|i| {
        let (mut a, mut b) = (1, 1);
        for &x in &points {
            if x != points[i] {
                a = product(a, (x ^ target) as u8);
                b = product(b, (x ^ points[i]) as u8);
            }
        }
        product(a, inverse(b))
    })
}

fn combine(dst: &mut [u8], input: &[u8], factor: u8) {
    let low: [u8; 16] = std::array::from_fn(|n| product(n as u8, factor));
    let high: [u8; 16] = std::array::from_fn(|n| product((n as u8) << 4, factor));
    #[cfg(target_arch = "x86_64")]
    let offset = if std::is_x86_feature_detected!("ssse3") {
        // SAFETY: SSSE3 доступен, границы проверены векторным циклом.
        unsafe { vector(dst, input, &low, &high) }
    } else {
        0
    };
    #[cfg(target_arch = "aarch64")]
    let offset = vector(dst, input, &low, &high);
    #[cfg(not(any(target_arch = "aarch64", target_arch = "x86_64")))]
    let offset = 0;
    for (a, &b) in dst[offset..].iter_mut().zip(&input[offset..]) {
        *a ^= low[(b & 15) as usize] ^ high[(b >> 4) as usize];
    }
}

#[cfg(target_arch = "x86_64")]
#[target_feature(enable = "ssse3")]
fn vector(dst: &mut [u8], input: &[u8], low: &[u8; 16], high: &[u8; 16]) -> usize {
    use std::arch::x86_64::*;
    let mask = _mm_set1_epi8(15);
    // SAFETY: таблицы и каждый элемент as_chunks содержат ровно 16 байт,
    // записи выполняются исключительно в уникальный выходной срез.
    unsafe {
        let a = _mm_loadu_si128(low.as_ptr().cast());
        let b = _mm_loadu_si128(high.as_ptr().cast());
        let n = dst.len().min(input.len()) / 16;
        for (out, src) in dst
            .as_chunks_mut::<16>()
            .0
            .iter_mut()
            .zip(input.as_chunks::<16>().0)
        {
            let x = _mm_loadu_si128(src.as_ptr().cast());
            let y = _mm_loadu_si128(out.as_ptr().cast());
            let lo = _mm_shuffle_epi8(a, _mm_and_si128(x, mask));
            let hi = _mm_shuffle_epi8(b, _mm_and_si128(_mm_srli_epi16::<4>(x), mask));
            _mm_storeu_si128(
                out.as_mut_ptr().cast(),
                _mm_xor_si128(y, _mm_xor_si128(lo, hi)),
            );
        }
        n * 16
    }
}
#[cfg(target_arch = "aarch64")]
fn vector(dst: &mut [u8], input: &[u8], low: &[u8; 16], high: &[u8; 16]) -> usize {
    use std::arch::aarch64::*;
    if !std::arch::is_aarch64_feature_detected!("neon") {
        return 0;
    }
    // SAFETY: NEON проверен, чтение и запись только по полным блокам.
    unsafe {
        let a = vld1q_u8(low.as_ptr());
        let b = vld1q_u8(high.as_ptr());
        let mask = vdupq_n_u8(15);
        let n = dst.len().min(input.len()) / 16;
        for (out, src) in dst
            .as_chunks_mut::<16>()
            .0
            .iter_mut()
            .zip(input.as_chunks::<16>().0)
        {
            let x = vld1q_u8(src.as_ptr());
            let lo = vqtbl1q_u8(a, vandq_u8(x, mask));
            let hi = vqtbl1q_u8(b, vshrq_n_u8::<4>(x));
            vst1q_u8(
                out.as_mut_ptr(),
                veorq_u8(vld1q_u8(out.as_ptr()), veorq_u8(lo, hi)),
            );
        }
        n * 16
    }
}

pub(super) struct Code(Vec<[u8; DATA]>);
impl Code {
    pub(super) fn new(parity: usize) -> Result<Self> {
        ensure!((1..=4).contains(&parity));
        let points = std::array::from_fn(|i| i);
        Ok(Self(
            (DATA..DATA + parity)
                .map(|target| weights(points, target))
                .collect(),
        ))
    }
    pub(super) fn encode(&self, shards: &mut [Vec<u8>]) -> Result<()> {
        ensure!(
            shards.len() == DATA + self.0.len()
                && shards.iter().all(|v| v.len() == shards[0].len())
        );
        let (data, checks) = shards.split_at_mut(DATA);
        for (dst, row) in checks.iter_mut().zip(&self.0) {
            dst.fill(0);
            for (src, &factor) in data.iter().zip(row) {
                combine(dst, src, factor)
            }
        }
        Ok(())
    }
    pub(super) fn reconstruct_data(&self, shards: &mut [Option<Vec<u8>>]) -> Result<()> {
        ensure!(shards.len() == DATA + self.0.len());
        if shards[..DATA].iter().all(Option::is_some) {
            return Ok(());
        }
        let mut good = shards
            .iter()
            .enumerate()
            .filter_map(|(i, v)| v.as_ref().map(|_| i));
        let mut points = [0; DATA];
        for i in &mut points {
            *i = good.next().context("insufficient recovery blocks")?;
        }
        let len = shards[points[0]].as_ref().context("missing shard")?.len();
        for i in 0..DATA {
            if shards[i].is_some() {
                continue;
            }
            let mut out = vec![0; len];
            for (j, factor) in points.into_iter().zip(weights(points, i)) {
                let src = shards[j].as_ref().context("missing shard")?;
                ensure!(src.len() == len);
                combine(&mut out, src, factor);
            }
            shards[i] = Some(out);
        }
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn all_erasures() {
        for count in 1..=4 {
            let code = Code::new(count).unwrap();
            let mut all: Vec<Vec<u8>> = (0..DATA + count)
                .map(|i| (0..79).map(|n| (i * 97 + n * 13) as u8).collect())
                .collect();
            code.encode(&mut all).unwrap();
            for mask in 0u32..1 << all.len() {
                if mask.count_ones() > count as u32 + 1 {
                    continue;
                }
                let mut damaged: Vec<_> = all
                    .iter()
                    .enumerate()
                    .map(|(i, v)| (mask & (1 << i) == 0).then(|| v.clone()))
                    .collect();
                let result = code.reconstruct_data(&mut damaged);
                if mask.count_ones() > count as u32 {
                    assert!(result.is_err());
                    continue;
                }
                result.unwrap();
                for i in 0..DATA {
                    assert_eq!(damaged[i].as_ref(), Some(&all[i]))
                }
            }
        }
    }
}
