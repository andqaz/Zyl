//! Двоичный диапазонный кодер LZMA. Один переход модели вероятностей
//! используется при записи и чтении. Каждая секция LZMA2 получает новый диапазон.
use anyhow::{Context, Result, ensure};
const MASKED_RANGE: bool = cfg!(all(
    any(windows, target_os = "linux"),
    target_arch = "x86_64"
));
const TOP: u32 = 1 << 24;
pub(super) trait Range {
    const WRITE: bool;
    #[inline]
    fn direct_bits(&mut self, bits: u32, value: u32) -> Result<u32> {
        let mut v = 0;
        for i in (0..bits).rev() {
            v = (v << 1) | self.direct((value >> i) & 1)?;
        }
        Ok(v)
    }
    fn literal<const MATCHED: bool>(&mut self, _: &mut [u16; 768], _: u8) -> Result<Option<usize>> {
        Ok(None)
    }
    fn bit(&mut self, prob: &mut u16, choice: u32) -> Result<u32>;
    fn direct(&mut self, choice: u32) -> Result<u32>;
}
#[inline]
fn update(p: &mut u16, one: bool) {
    if one {
        *p -= *p >> 5
    } else {
        *p += (2048 - *p) >> 5
    }
}
pub(super) struct Encoder {
    low: u64,
    range: u32,
    cache: u8,
    pending: usize,
    bytes: Vec<u8>,
}
impl Encoder {
    pub fn new() -> Self {
        Self {
            low: 0,
            range: u32::MAX,
            cache: 0,
            pending: 1,
            bytes: Vec::new(),
        }
    }
    pub fn size(&self) -> usize {
        self.bytes.len() + self.pending
    }
    fn shift(&mut self) {
        let lo = self.low as u32;
        let carry = (self.low >> 32) as u8;
        if lo < 0xff000000 || carry != 0 {
            self.bytes.push(self.cache.wrapping_add(carry));
            if !MASKED_RANGE || self.pending > 1 {
                self.bytes.resize(
                    self.bytes.len() + self.pending - 1,
                    255u8.wrapping_add(carry),
                );
            }
            self.cache = (lo >> 24) as u8;
            self.pending = 0;
        }
        self.pending += 1;
        self.low = u64::from(lo << 8)
    }
    #[inline]
    fn split(&mut self, bound: u32, b: u32) {
        if MASKED_RANGE {
            // У литералов двоичных файлов следующий бит плохо предсказуем.
            // Маска выбирает тот же поддиапазон без перехода по значению бита.
            debug_assert!(b <= 1);
            let mask = b.wrapping_neg();
            self.low += u64::from(bound & mask);
            self.range = (bound & !mask) | ((self.range - bound) & mask);
        } else if b == 0 {
            self.range = bound
        } else {
            self.low += u64::from(bound);
            self.range -= bound
        }
        if self.range < TOP {
            self.range <<= 8;
            self.shift()
        }
    }
    pub fn drain(&mut self, out: &mut impl std::io::Write) -> std::io::Result<()> {
        out.write_all(&self.bytes)?;
        self.bytes.clear();
        Ok(())
    }
    pub fn finish(mut self) -> Vec<u8> {
        for _ in 0..5 {
            self.shift()
        }
        self.bytes
    }
}
impl Range for Encoder {
    const WRITE: bool = true;
    #[inline]
    fn bit(&mut self, p: &mut u16, b: u32) -> Result<u32> {
        self.split((self.range >> 11) * u32::from(*p), b);
        if MASKED_RANGE {
            let zero = *p + ((2048 - *p) >> 5);
            let one = *p - (*p >> 5);
            *p = if b == 0 { zero } else { one };
        } else {
            update(p, b != 0);
        }
        Ok(b)
    }
    #[inline]
    fn direct(&mut self, b: u32) -> Result<u32> {
        self.range &= !1;
        self.split(self.range >> 1, b);
        Ok(b)
    }
}
pub(super) struct Decoder<R> {
    code: u32,
    range: u32,
    input: R,
}
impl<R: std::io::BufRead> Decoder<R> {
    pub fn new(mut input: R) -> Result<Self> {
        let mut h = [0; 5];
        input.read_exact(&mut h)?;
        ensure!(h[0] == 0, "invalid LZMA range header");
        let code = u32::from_be_bytes(h[1..].try_into()?);
        ensure!(code != u32::MAX);
        Ok(Self {
            code,
            range: u32::MAX,
            input,
        })
    }
    #[inline]
    fn split(&mut self, bound: u32) -> Result<u32> {
        let one = self.code >= bound;
        // На несжимаемых данных исход бита непредсказуем.
        self.code -= if one { bound } else { 0 };
        self.range = if one { self.range - bound } else { bound };
        if self.range < TOP {
            let b = *self
                .input
                .fill_buf()?
                .first()
                .context("truncated LZMA range")?;
            self.input.consume(1);
            self.code = (self.code << 8) | u32::from(b);
            self.range <<= 8;
        }
        Ok(one as u32)
    }
    pub fn empty(&mut self) -> Result<bool> {
        Ok(self.input.fill_buf()?.is_empty())
    }
    pub fn done(&self) -> bool {
        self.code == 0
    }
}
impl<R: std::io::BufRead> Range for Decoder<R> {
    const WRITE: bool = false;
    #[inline]
    fn direct_bits(&mut self, bits: u32, _: u32) -> Result<u32> {
        // Прямые биты не обращаются к модели. Нормализация нужна только
        // после исчерпания старших разрядов диапазона.
        let mut n = bits;
        let mut result = 0;
        while n > 0 {
            let count = n.min(8 - self.range.leading_zeros());
            for _ in 0..count {
                self.range >>= 1;
                let one = self.code >= self.range;
                self.code -= if one { self.range } else { 0 };
                result = (result << 1) | one as u32;
            }
            if self.range < TOP {
                let byte = *self
                    .input
                    .fill_buf()?
                    .first()
                    .context("truncated direct bits")?;
                self.input.consume(1);
                self.range <<= 8;
                self.code = (self.code << 8) | u32::from(byte);
            }
            n -= count;
        }
        Ok(result)
    }
    #[inline]
    fn literal<const MATCHED: bool>(
        &mut self,
        probs: &mut [u16; 768],
        reference: u8,
    ) -> Result<Option<usize>> {
        // За восемь бит диапазон требует не более восьми байтов. Остаток
        // буфера обрабатываем обычным путём без чтения за пределом секции.
        let Some(bytes) = self.input.fill_buf()?.first_chunk::<8>() else {
            return Ok(None);
        };
        // Старшие 32 бита содержат код, младшие — следующие четыре
        // байта. Одним сдвигом нормализуем диапазон и вводим нужный байт.
        let next = u64::from_be_bytes(*bytes);
        let mut code = (u64::from(self.code) << 32) | (next >> 32);
        let mut range = self.range;
        let mut used = 0u32;
        let mut symbol = 1usize;
        let mut matched = MATCHED;
        for half in [4, 0] {
            if half == 0 {
                code |= (next & 0xffff_ffff) >> (32 - used);
            }
            for shift in (half..half + 4).rev() {
                let expected = ((reference >> shift) & 1) as usize;
                let offset = if matched { (1 + expected) << 8 } else { 0 };
                let p = &mut probs[symbol + offset];
                let bound = (range >> 11) * u32::from(*p);
                let one = code >= u64::from(bound) << 32;
                let zero_prob = *p + ((2048 - *p) >> 5);
                *p = if one { *p - (*p >> 5) } else { zero_prob };
                code -= if one { u64::from(bound) << 32 } else { 0 };
                range = if one { range - bound } else { bound };
                matched &= expected == one as usize;
                symbol = symbol * 2 + one as usize;
                let bits = u32::from(range < TOP) * 8;
                code <<= bits;
                range <<= bits;
                used += bits;
            }
        }
        self.code = (code >> 32) as u32;
        self.range = range;
        self.input.consume((used / 8) as usize);
        Ok(Some(symbol - 256))
    }
    #[inline]
    fn bit(&mut self, p: &mut u16, _: u32) -> Result<u32> {
        let value = *p;
        let bound = (self.range >> 11) * u32::from(value);
        let zero = value + ((2048 - value) >> 5);
        let one = value - (value >> 5);
        *p = if self.code >= bound { one } else { zero };
        let b = self.split(bound)?;
        Ok(b)
    }
    #[inline]
    fn direct(&mut self, _: u32) -> Result<u32> {
        self.range &= !1;
        self.split(self.range >> 1)
    }
}
