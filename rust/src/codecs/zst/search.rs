//! Поиск повторов для Zstandard. Хеши ссылаются на позиции в окне
//! текущего кадра. Совпадение всегда подтверждается исходными байтами.
use super::{encode::WINDOW, encode_seq::Sequence};
pub(super) struct Matcher {
    table: Vec<u32>,
    longer: Vec<u32>,
    bits: u32,
    depth: usize,
}
fn key(data: &[u8], p: usize, bits: u32) -> usize {
    let v = u32::from_le_bytes([data[p], data[p + 1], data[p + 2], data[p + 3]]);
    (v.wrapping_mul(2654435761) >> (32 - bits)) as usize
}
fn length(src: &[u8], i: usize, p: usize) -> usize {
    if src[i..i + 4] != src[p..p + 4] {
        return 0;
    }
    let mut n = 4;
    while i + n + 8 <= src.len() {
        let a = u64::from_le_bytes(src[i + n..i + n + 8].try_into().unwrap());
        let b = u64::from_le_bytes(src[p + n..p + n + 8].try_into().unwrap());
        if a != b {
            return n + (a ^ b).trailing_zeros() as usize / 8;
        }
        n += 8
    }
    while i + n < src.len() && src[i + n] == src[p + n] {
        n += 1
    }
    n
}
impl Matcher {
    pub(super) fn new(level: i32) -> Self {
        Self {
            table: vec![],
            longer: vec![],
            bits: match level {
                ..=3 => 14,
                4..=8 => 16,
                _ => 17,
            },
            depth: match level {
                ..=3 => 1,
                4..=8 => 2,
                9..=13 => 4,
                _ => 8,
            },
        }
    }
    pub fn shift(&mut self, amount: usize) {
        for v in self.table.iter_mut().chain(self.longer.iter_mut()) {
            *v = v.saturating_sub(amount as u32)
        }
    }
    fn long_key(&self, data: &[u8], p: usize) -> usize {
        let mut v = [0; 8];
        v.copy_from_slice(&data[p..p + 8]);
        (u64::from_le_bytes(v).wrapping_mul(0x9e3779b97f4a7c15) >> (64 - self.bits)) as usize
    }
    fn push(&mut self, data: &[u8], i: usize) {
        if self.depth > 1 && i + 8 <= data.len() {
            let h = self.long_key(data, i);
            self.longer[h] = i as u32 + 1;
        }
        let start = key(data, i, self.bits) * self.depth;
        let bucket = &mut self.table[start..start + self.depth];
        bucket.copy_within(..self.depth - 1, 1);
        bucket[0] = i as u32 + 1;
    }
    pub fn parse(
        &mut self,
        data: &[u8],
        start: usize,
        offsets: &mut [usize; 3],
        literals: &mut Vec<u8>,
        seq: &mut Vec<Sequence>,
    ) {
        if self.table.is_empty() {
            self.bits = self
                .bits
                .min(data.len().next_power_of_two().trailing_zeros().max(9));
            if self.depth > 1 {
                self.longer.resize(1 << self.bits, 0)
            }
            self.table.resize(self.depth << self.bits, 0)
        }
        let mut i = start;
        let mut anchor = start;
        let mut misses = 0usize;
        while i + 4 <= data.len() {
            let h = key(data, i, self.bits) * self.depth;
            let mut best = 0;
            let mut dist = 0;
            // Повторяемое смещение особенно выгодно в журналах, записях
            // таблиц и сгенерированных структурах с небольшим числом изменений.
            if offsets[0] <= i && i > anchor {
                best = length(data, i, i - offsets[0]);
                dist = offsets[0]
            }
            if best < 32 && self.depth > 1 && i + 8 <= data.len() {
                let prev = self.longer[self.long_key(data, i)] as usize;
                if prev > 0 && i + 1 - prev <= WINDOW {
                    let n = length(data, i, prev - 1);
                    if n > best + 1 {
                        best = n;
                        dist = i + 1 - prev
                    }
                }
            }
            for p in self.table[h..h + self.depth].iter().copied() {
                if best >= 32 {
                    break;
                }
                if p == 0 {
                    break;
                }
                let p = p as usize - 1;
                if i - p > WINDOW {
                    break;
                }
                let n = length(data, i, p);
                if n > best && (best < 4 || n >= best + 2) {
                    best = n;
                    dist = i - p;
                    if n >= 64 {
                        break;
                    }
                }
            }
            self.push(data, i);
            if (4..64).contains(&best) && self.depth > 1 && i + 9 <= data.len() {
                let mut delay = false;
                for step in 1..=3.min(data.len() - i - 8) {
                    let next = i + step;
                    let p = self.longer[self.long_key(data, next)] as usize;
                    if offsets[0] <= next
                        && length(data, next, next - offsets[0]) + 1 >= best + step
                        || p > 0
                            && next + 1 - p <= WINDOW
                            && length(data, next, p - 1) > best + step
                    {
                        delay = true;
                        break;
                    }
                }
                if delay {
                    i += 1;
                    continue;
                }
            }
            if best < 4 {
                misses += 1;
                i += 1 + (misses >> 7).min(8);
                continue;
            }
            misses = 0;
            let end = i + best;
            while i > anchor && i > dist && data[i - 1] == data[i - dist - 1] {
                i -= 1
            }
            let lit = i - anchor;
            literals.extend_from_slice(&data[anchor..i]);
            let [a, b, c] = *offsets;
            let code = if dist == a && lit != 0 {
                1
            } else if dist == b {
                *offsets = [b, a, c];
                2 - usize::from(lit == 0)
            } else if dist == c {
                *offsets = [c, a, b];
                3 - usize::from(lit == 0)
            } else {
                *offsets = [dist, a, b];
                dist + 3
            };
            seq.push(Sequence {
                lit,
                len: end - i,
                off: code,
            });
            if self.depth > 1 {
                for p in (i + 1..end.saturating_sub(3).min(i + 65)).step_by(3) {
                    if p + 8 <= data.len() {
                        let h = self.long_key(data, p);
                        self.longer[h] = p as u32 + 1
                    }
                }
            }
            for j in end.saturating_sub(3).max(i + 1)..end {
                if j + 4 <= data.len() {
                    self.push(data, j);
                }
            }
            i = end;
            anchor = end
        }
        literals.extend_from_slice(&data[anchor..])
    }
}
