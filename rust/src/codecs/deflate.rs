//! Поток RFC 1951. Выбирает минимальное из трёх представлений блока
//! по реальным битовым затратам, включая описание динамических деревьев.
use super::matches::Finder;
use std::cmp::Reverse;
use std::collections::BinaryHeap;

pub(super) const LENGTH: [usize; 29] = [
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131,
    163, 195, 227, 258,
];
pub(super) const LBITS: [usize; 29] = [
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0,
];
pub(super) const DISTANCE: [usize; 30] = [
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537,
    2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577,
];
pub(super) const DBITS: [usize; 30] = [
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13,
    13,
];
pub(super) const ORDER: [usize; 19] = [
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15,
];
pub(super) fn fixed() -> [u8; 288] {
    let mut v = [8; 288];
    v[144..256].fill(9);
    v[256..280].fill(7);
    v
}
#[derive(Default)]
struct Writer {
    bytes: Vec<u8>,
    pending: usize,
    count: usize,
}
impl Writer {
    fn put(&mut self, value: usize, n: usize) {
        self.pending |= value << self.count;
        self.count += n;
        while self.count >= 8 {
            self.bytes.push(self.pending as u8);
            self.pending >>= 8;
            self.count -= 8;
        }
    }
    fn align(&mut self) {
        self.put(0, (8 - self.count) & 7)
    }
}
fn lengths(freq: &[usize], max: u8) -> Vec<u8> {
    let mut counts = freq.to_vec();
    loop {
        let mut q = BinaryHeap::new();
        for (i, &n) in counts.iter().enumerate() {
            if n != 0 {
                q.push(Reverse((n, i)))
            }
        }
        if q.is_empty() {
            q.push(Reverse((1, 0)))
        }
        if q.len() == 1 {
            let i = usize::from(q.peek().unwrap().0.1 == 0);
            q.push(Reverse((1, i)))
        }
        let mut nodes = Vec::new();
        while q.len() > 1 {
            let Reverse((a, i)) = q.pop().unwrap();
            let Reverse((b, j)) = q.pop().unwrap();
            q.push(Reverse((a + b, freq.len() + nodes.len())));
            nodes.push((i, j));
        }
        let mut lens = vec![0u8; freq.len() + nodes.len()];
        for (idx, &(i, j)) in nodes.iter().enumerate().rev() {
            let n = lens[freq.len() + idx] + 1;
            lens[i] = n;
            lens[j] = n
        }
        lens.truncate(freq.len());
        if lens.iter().all(|&l| l <= max) {
            return lens;
        }
        for n in &mut counts {
            *n = n.div_ceil(2)
        }
    }
}
fn codes(lens: &[u8]) -> Vec<usize> {
    let mut next = [0; 16];
    for &len in lens {
        if len != 0 {
            next[len as usize] += 1usize
        }
    }
    let mut start = 0;
    for n in &mut next {
        let count = *n;
        *n = start;
        start = (start + count) << 1
    }
    lens.iter()
        .map(|&l| {
            if l == 0 {
                return 0;
            }
            let n = &mut next[l as usize];
            *n += 1;
            (*n - 1).reverse_bits() >> (usize::BITS - u32::from(l))
        })
        .collect()
}
fn header(out: &mut Writer, lit: &[u8], dist: &[u8]) {
    let mut runs = Vec::new();
    let all = [lit, dist].concat();
    let mut i = 0;
    while i < all.len() {
        let symbol = all[i] as usize;
        let mut n = all[i..]
            .iter()
            .take_while(|&&x| x as usize == symbol)
            .count();
        i += n;
        if symbol == 0 {
            while n >= 11 {
                let len = n.min(138);
                runs.push((18, len - 11, 7));
                n -= len
            }
            if n >= 3 {
                runs.push((17, n - 3, 3));
                n = 0
            }
        } else {
            runs.push((symbol, 0, 0));
            n -= 1;
            while n >= 3 {
                let len = n.min(6);
                runs.push((16, len - 3, 2));
                n -= len
            }
        }
        for _ in 0..n {
            runs.push((symbol, 0, 0))
        }
    }
    let mut freq = [0; 19];
    for &(id, _, _) in &runs {
        freq[id] += 1
    }
    let lens = lengths(&freq, 7);
    let bits = codes(&lens);
    let m = ORDER.iter().rposition(|&i| lens[i] != 0).unwrap().max(3) + 1;
    out.put(lit.len() - 257, 5);
    out.put(dist.len() - 1, 5);
    out.put(m - 4, 4);
    for &i in &ORDER[..m] {
        out.put(lens[i] as usize, 3)
    }
    for (id, x, n) in runs {
        out.put(bits[id], lens[id] as usize);
        out.put(x, n)
    }
}
fn cost(lens: &[u8], freq: &[usize]) -> usize {
    lens.iter().zip(freq).map(|(&l, &n)| l as usize * n).sum()
}
fn block(out: &mut Writer, data: &[u8], start: usize, end: usize, find: &mut Finder, last: bool) {
    let mut freq = [0; 286];
    let mut offsets = [0; 30];
    let mut seq = Vec::new();
    let mut extras = 0;
    let mut pos = start;
    while pos < end {
        let (len, d) = find.find(data, pos, 258.min(end - pos));
        if len < 3 || len == 3 && d > 4096 {
            let symbol = data[pos];
            freq[symbol as usize] += 1;
            seq.push((symbol as u16, 0u8, 0u8, 0u16));
            pos += 1;
        } else {
            let i = LENGTH.partition_point(|&v| v <= len) - 1;
            let j = DISTANCE.partition_point(|&v| v <= d) - 1;
            freq[257 + i] += 1;
            offsets[j] += 1;
            extras += LBITS[i] + DBITS[j];
            seq.push((
                (257 + i) as u16,
                j as u8,
                (len - LENGTH[i]) as u8,
                (d - DISTANCE[j]) as u16,
            ));
            for p in pos + 1..pos + len {
                find.put(data, p);
            }
            pos += len;
        }
    }
    freq[256] = 1;
    seq.push((256, 0, 0, 0));
    let mut lit = lengths(&freq, 15);
    let mut dist = lengths(&offsets, 15);
    while lit.last() == Some(&0) {
        lit.pop();
    }
    while dist.last() == Some(&0) {
        dist.pop();
    }
    let mut description = Writer::default();
    header(&mut description, &lit, &dist);
    let dynamic =
        description.bytes.len() * 8 + description.count + cost(&lit, &freq) + cost(&dist, &offsets);
    let fixed_cost = cost(&fixed(), &freq) + 5 * offsets.iter().sum::<usize>();
    out.put(last as usize, 1);
    if dynamic.min(fixed_cost) + extras >= 32 + (end - start) * 8 + ((14 - out.count) & 7) {
        out.put(0, 2);
        out.align();
        let n = (end - start) as u16;
        out.bytes.extend(n.to_le_bytes());
        out.bytes.extend((!n).to_le_bytes());
        out.bytes.extend_from_slice(&data[start..end]);
        return;
    }
    if dynamic < fixed_cost {
        out.put(2, 2);
        for b in description.bytes {
            out.put(b as usize, 8)
        }
        out.put(description.pending, description.count);
    } else {
        out.put(1, 2);
        lit = fixed().to_vec();
        dist = vec![5; 32]
    }
    let a = codes(&lit);
    let b = codes(&dist);
    for (symbol, j, x, y) in seq {
        let s = symbol as usize;
        out.put(a[s], lit[s] as usize);
        if s > 256 {
            let k = j as usize;
            out.put(x as usize, LBITS[s - 257]);
            out.put(b[k], dist[k] as usize);
            out.put(y as usize, DBITS[k]);
        }
    }
}
fn append(out: &mut Writer, data: &[u8], level: u32, last: bool) {
    let mut find = Finder::new(data.len(), 32768, level);
    let mut pos = 0;
    loop {
        let (end, store) = super::matches::span(data, pos, 65535, &find);
        if store {
            out.put(usize::from(last && end == data.len()), 3);
            out.align();
            let len = (end - pos) as u16;
            out.bytes.extend(len.to_le_bytes());
            out.bytes.extend((!len).to_le_bytes());
            out.bytes.extend_from_slice(&data[pos..end]);
            for i in pos..end {
                find.put(data, i);
            }
        } else {
            block(out, data, pos, end, &mut find, last && end == data.len());
        }
        if end == data.len() {
            break;
        }
        pos = end
    }
}

use super::Compression;
use std::io::{self, Write};

/// Кодер ZIP и GZIP. Сохраняет неполный байт между порциями входа.
pub struct DeflateEncoder<W> {
    output: W,
    input: Vec<u8>,
    level: u32,
    bits: Writer,
}
impl<W: Write> DeflateEncoder<W> {
    /// Принимает непрерывный поток с заданной глубиной поиска.
    pub fn new(output: W, level: Compression) -> Self {
        Self {
            output,
            input: Vec::new(),
            level: level.level(),
            bits: Writer::default(),
        }
    }
    /// Возвращает ссылку на получателя сжатых байтов.
    pub fn get_ref(&self) -> &W {
        &self.output
    }
    fn emit(&mut self, last: bool) -> io::Result<()> {
        crate::checkpoint()?;
        if self.level == 0 {
            let n = self.input.len() as u16;
            self.bits.put(usize::from(last), 3);
            self.bits.align();
            self.bits.bytes.extend(n.to_le_bytes());
            self.bits.bytes.extend((!n).to_le_bytes());
            self.bits.bytes.extend_from_slice(&self.input);
        } else {
            append(&mut self.bits, &self.input, self.level, last);
        }
        if last {
            self.bits.align()
        }
        self.output.write_all(&self.bits.bytes)?;
        self.bits.bytes.clear();
        self.input.clear();
        Ok(())
    }
    /// Записывает завершающий блок и возвращает получателя.
    pub fn finish(mut self) -> io::Result<W> {
        self.emit(true)?;
        Ok(self.output)
    }
}
impl<W: Write> Write for DeflateEncoder<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        let cap = if self.level == 0 { 65535 } else { 1 << 20 };
        if self.input.len() == cap {
            self.emit(false)?
        }
        let n = b.len().min(cap - self.input.len());
        self.input.extend_from_slice(&b[..n]);
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        if !self.input.is_empty() {
            self.emit(false)?
        }
        self.output.flush()
    }
}
