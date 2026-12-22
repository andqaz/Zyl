//! Запись префиксных деревьев Brotli. Для малого алфавита используется
//! простое описание, для разреженных деревьев сжимаются серии нулевых длин.
use super::ORDER;
pub(super) struct Writer {
    pub bytes: Vec<u8>,
    bits: u64,
    used: usize,
}
impl Writer {
    pub fn new() -> Self {
        Self {
            bytes: Vec::new(),
            bits: 0,
            used: 0,
        }
    }
    #[inline]
    pub fn put(&mut self, n: usize, v: usize) {
        debug_assert!(n <= 24 && v < (1 << n));
        self.bits |= (v as u64) << self.used;
        self.used += n;
        if self.used >= 32 {
            self.bytes
                .extend_from_slice(&(self.bits as u32).to_le_bytes());
            self.bits >>= 32;
            self.used -= 32;
        }
    }
    pub fn align(&mut self) {
        self.bytes
            .extend_from_slice(&self.bits.to_le_bytes()[..self.used.div_ceil(8)]);
        self.bits = 0;
        self.used = 0;
    }
}
#[derive(Clone, Copy, Default)]
pub(super) struct Code {
    value: u16,
    width: u8,
}
impl Code {
    #[inline]
    pub fn emit(self, out: &mut Writer) {
        out.put(self.width as usize, self.value as usize)
    }
}
fn lengths(freq: &[u32], max: u8) -> Vec<u8> {
    let weights: Vec<_> = freq.iter().copied().filter(|v| *v > 0).collect();
    let mut lens = vec![0; freq.len()];
    if weights.is_empty() {
        return lens;
    }
    if weights.len() == 1 {
        lens[freq.iter().position(|v| *v != 0).unwrap()] = 1;
    } else {
        let sizes = crate::huffman::lengths(&weights, max);
        for ((i, _), k) in freq.iter().enumerate().filter(|(_, f)| **f != 0).zip(sizes) {
            lens[i] = k
        }
    }
    lens
}
fn canonical(lens: &[u8]) -> Vec<Code> {
    let mut result = vec![Code::default(); lens.len()];
    if lens.iter().filter(|&&k| k != 0).count() <= 1 {
        return result;
    }
    let mut next = [0usize; 16];
    for &k in lens {
        if k != 0 {
            next[k as usize] += 1
        }
    }
    let mut cursor = 0;
    for value in &mut next {
        let count = *value;
        *value = cursor;
        cursor = (cursor + count) * 2;
    }
    for (code, &n) in result.iter_mut().zip(lens) {
        if n != 0 {
            let i = &mut next[n as usize];
            *code = Code {
                value: (*i as u16).reverse_bits() >> (16 - n),
                width: n,
            };
            *i += 1;
        }
    }
    result
}
fn zeros(n: usize, runs: &mut Vec<(usize, usize)>) {
    match n {
        0..=2 => runs.extend(std::iter::repeat_n((0, 0), n)),
        3..=10 => runs.push((17, n - 3)),
        _ => {
            zeros((n - 3) / 8 + 2, runs);
            runs.push((17, (n - 3) % 8))
        }
    }
}
pub(super) fn write_tree(out: &mut Writer, freq: &[u32]) -> Vec<Code> {
    let mut ids: Vec<_> = freq
        .iter()
        .enumerate()
        .filter(|(_, v)| **v != 0)
        .map(|(i, _)| i)
        .collect();
    if ids.is_empty() {
        ids.push(0)
    }
    let mut lens = lengths(freq, 15);
    if ids.len() <= 4 {
        ids.sort_by_key(|&i| (lens[i], i));
        out.put(2, 1);
        out.put(2, ids.len() - 1);
        for &i in &ids {
            out.put((freq.len() - 1).ilog2() as usize + 1, i)
        }
        if ids.len() == 4 {
            out.put(1, usize::from(lens[ids[0]] == 1))
        }
        return canonical(&lens);
    }
    lens.truncate(ids.last().unwrap() + 1);
    let mut runs = Vec::new();
    let mut gap = 0;
    for &value in &lens {
        if value == 0 {
            gap += 1;
            continue;
        }
        zeros(gap, &mut runs);
        runs.push((value as usize, 0));
        gap = 0;
    }
    let mut counts = [0; 18];
    for &(s, _) in &runs {
        counts[s] += 1;
    }
    let small = lengths(&counts, 5);
    let end = if counts.iter().filter(|&&v| v != 0).count() == 1 {
        18
    } else {
        ORDER.iter().rposition(|&id| small[id] != 0).unwrap() + 1
    };
    out.put(2, 0);
    for &id in &ORDER[..end] {
        let (n, v) = [(2, 0), (4, 7), (3, 3), (2, 2), (2, 1), (4, 15)][small[id] as usize];
        out.put(n, v)
    }
    let secondary = canonical(&small);
    for (s, bits) in runs {
        secondary[s].emit(out);
        if s == 17 {
            out.put(3, bits)
        }
    }
    canonical(&lens)
}
