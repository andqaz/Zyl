//! CRC-32/IEEE для контейнеров и потоковых кодеков. Единое состояние
//! позволяет продолжать вычисление после разделения данных на тома.
const POLY: u32 = 0xedb88320;
const TABLE: [[u32; 256]; 8] = {
    let mut table = [[0; 256]; 8];
    let mut i = 0;
    while i < 256 {
        let mut value = i as u32;
        let mut k = 0;
        while k < 64 {
            value = (value >> 1) ^ if value & 1 == 1 { POLY } else { 0 };
            if k % 8 == 7 {
                table[k / 8][i] = value
            }
            k += 1;
        }
        i += 1;
    }
    table
};

fn portable(mut state: u32, bytes: &[u8]) -> u32 {
    let (words, tail) = bytes.as_chunks::<8>();
    for word in words {
        let x = u64::from_le_bytes(*word) ^ state as u64;
        state = 0;
        for i in 0..8 {
            state ^= TABLE[7 - i][((x >> (8 * i)) & 255) as usize]
        }
    }
    for &v in tail {
        state = (state >> 8) ^ TABLE[0][((state as u8) ^ v) as usize];
    }
    state
}

#[cfg(target_arch = "aarch64")]
const STRIDE: usize = 1024;

// Сдвиг остатка через STRIDE нулевых байтов — линейное преобразование.
// Строим его по 32 базисным векторам, без дополнительных библиотек.
#[cfg(target_arch = "aarch64")]
const SHIFT: [[u32; 256]; 4] = {
    let mut table = [[0; 256]; 4];
    let mut i = 0;
    while i < 32 {
        let mut value = 1u32 << i;
        let mut n = 0;
        while n < STRIDE {
            value = (value >> 8) ^ TABLE[0][(value & 255) as usize];
            n += 1;
        }
        let bit = 1usize << (i % 8);
        let mut k = 0;
        while k < bit {
            table[i / 8][k + bit] = table[i / 8][k] ^ value;
            k += 1;
        }
        i += 1;
    }
    table
};

#[cfg(target_arch = "aarch64")]
fn shift(crc: u32) -> u32 {
    let [a, b, c, d] = crc.to_le_bytes();
    SHIFT[0][a as usize] ^ SHIFT[1][b as usize] ^ SHIFT[2][c as usize] ^ SHIFT[3][d as usize]
}

#[cfg(target_arch = "aarch64")]
#[target_feature(enable = "crc")]
fn arm(mut state: u32, bytes: &[u8]) -> u32 {
    use std::arch::aarch64::__crc32d;
    // Четыре независимые цепочки убирают зависимость между соседними CRC32X.
    let (chunks, rest) = bytes.as_chunks::<{ 4 * STRIDE }>();
    for group in chunks {
        let mut sums = [state, 0, 0, 0];
        let words = group.as_chunks::<8>().0;
        for i in 0..STRIDE / 8 {
            for lane in 0..4 {
                sums[lane] = __crc32d(
                    sums[lane],
                    u64::from_le_bytes(words[lane * (STRIDE / 8) + i]),
                );
            }
        }
        state = shift(shift(shift(sums[0]) ^ sums[1]) ^ sums[2]) ^ sums[3];
    }
    let (words, tail) = rest.as_chunks::<8>();
    for word in words {
        state = __crc32d(state, u64::from_le_bytes(*word));
    }
    portable(state, tail)
}

#[cfg(target_arch = "x86_64")]
#[path = "crc_wide.rs"]
mod crc_wide;
#[cfg(target_arch = "x86_64")]
mod x86 {

    use std::arch::x86_64::*;
    // Остаток x^degree по полиному IEEE в отражённом представлении.
    pub(super) const fn factor(degree: usize) -> i64 {
        let mut v = 1u32;
        let mut i = 0;
        while i < degree {
            v = (v << 1) ^ if v >> 31 == 1 { 0x04c11db7 } else { 0 };
            i += 1;
        }
        (v.reverse_bits() as i64) << 32
    }
    #[target_feature(enable = "pclmulqdq")]
    #[inline]
    pub(super) fn combine(x: __m128i, k: __m128i, y: __m128i) -> __m128i {
        _mm_xor_si128(
            y,
            _mm_xor_si128(
                _mm_clmulepi64_si128::<0>(x, k),
                _mm_clmulepi64_si128::<17>(x, k),
            ),
        )
    }
    #[target_feature(enable = "pclmulqdq")]
    pub(super) fn update(state: u32, bytes: &[u8]) -> u32 {
        let (groups, tail) = bytes.as_chunks::<64>();
        // Коэффициенты зависят только от ширины шага. Вычисляем их
        // при компиляции даже в сборках без разворачивания циклов.
        let wide = _mm_set_epi64x(const { factor(511) }, const { factor(575) });
        let small = _mm_set_epi64x(const { factor(127) }, const { factor(191) });
        let mut lanes = [_mm_setzero_si128(); 4];
        // Каждый блок содержит ровно четыре вектора. Выравнивание не требуется.
        for (j, group) in groups.iter().enumerate() {
            for (i, lane) in lanes.iter_mut().enumerate() {
                // SAFETY: i < 4, читаем 16 байт внутри массива из 64 байт.
                let next = unsafe { _mm_loadu_si128(group.as_ptr().add(i * 16).cast()) };
                *lane = if j == 0 {
                    next
                } else {
                    combine(*lane, wide, next)
                };
            }
            if j == 0 {
                lanes[0] = _mm_xor_si128(lanes[0], _mm_cvtsi32_si128(state as i32));
            }
        }
        let mut folded = lanes[0];
        for &lane in &lanes[1..] {
            folded = combine(folded, small, lane);
        }
        // SAFETY: оба представления занимают 16 байт, все значения допустимы.
        let last: [u8; 16] = unsafe { std::mem::transmute(folded) };
        super::portable(super::portable(0, &last), tail)
    }
}

/// Состояние потока IEEE CRC-32 до финального инвертирования.
#[derive(Clone, Debug)]
pub struct Hasher(u32);
impl Default for Hasher {
    fn default() -> Self {
        Self::new()
    }
}
impl Hasher {
    /// Начинает вычисление с пустого потока.
    pub const fn new() -> Self {
        Self(!0)
    }
    /// Продолжает вычисление с опубликованной контрольной суммы префикса.
    pub const fn new_with_initial(value: u32) -> Self {
        Self(!value)
    }
    /// Возвращает контрольную сумму всех переданных байтов.
    pub const fn finalize(self) -> u32 {
        !self.0
    }
    /// Начинает новый независимый поток.
    pub fn reset(&mut self) {
        *self = Self::new()
    }
    /// Добавляет фрагмент, выбирая доступные инструкции текущего процессора.
    #[inline]
    pub fn update(&mut self, bytes: &[u8]) {
        #[cfg(target_arch = "x86_64")]
        if bytes.len() >= 128 && std::is_x86_feature_detected!("pclmulqdq") {
            // SAFETY: проверена поддержка PCLMUL, вход содержит полные группы.
            self.0 = if bytes.len() >= 1024
                && std::is_x86_feature_detected!("avx2")
                && std::is_x86_feature_detected!("vpclmulqdq")
            {
                // SAFETY: проверены все три расширения и минимальная длина.
                unsafe { crc_wide::update(self.0, bytes) }
            } else {
                unsafe { x86::update(self.0, bytes) }
            };
            return;
        }
        #[cfg(target_arch = "aarch64")]
        if std::arch::is_aarch64_feature_detected!("crc") {
            // SAFETY: проверена доступность инструкций CRC32.
            self.0 = unsafe { arm(self.0, bytes) };
            return;
        }
        self.0 = portable(self.0, bytes);
    }
}
/// Вычисляет CRC-32/IEEE для одного фрагмента.
pub fn hash(data: &[u8]) -> u32 {
    let mut h = Hasher::new();
    h.update(data);
    h.finalize()
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn ieee_vectors() {
        assert_eq!(hash(b"123456789"), 0xcbf43926);
        assert_eq!(hash(&[]), 0);
        let buf: Vec<_> = (0..10000).map(|n| ((n * 89) ^ (n >> 3)) as u8).collect();
        for len in (0..1281).chain([4095, 4096, 4097, 8192, 9999]) {
            let src = &buf[1..=len];
            let expected = !portable(!0, src);
            assert_eq!(hash(src), expected, "len {len}");
            let split = len / 3;
            let mut h = Hasher::new_with_initial(hash(&src[..split]));
            h.update(&src[split..]);
            assert_eq!(h.finalize(), expected);
        }
    }
}
