//! Формирует блоки BZip2 с RLE, BWT, перемещением символов и кодами
//! Хаффмана. Между блоками сохраняются только биты на стыке и общая CRC.
use super::*;
use std::io::Write;
struct Bits {
    data: Vec<u8>,
    bits: u64,
    n: u8,
}
impl Bits {
    fn put(&mut self, n: u8, value: u64) {
        self.bits = (self.bits << n) | value;
        self.n += n;
        while self.n >= 8 {
            self.n -= 8;
            self.data.push((self.bits >> self.n) as u8)
        }
    }
}
fn zeros(seq: &mut Vec<u16>, mut n: usize) {
    while n > 0 {
        n -= 1;
        seq.push((n & 1) as u16);
        n >>= 1
    }
}
fn transform(bits: &mut Bits, data: &[u8]) -> (Vec<u16>, usize) {
    let order = sort::order(data);
    let mut mask = [0u16; 16];
    let mut groups = 0;
    for &v in data {
        mask[v as usize >> 4] |= 0x8000 >> (v & 15);
        groups |= 0x8000 >> (v >> 4)
    }
    let mut symbols: Vec<u8> = (0..=255u8)
        .filter(|v| mask[*v as usize >> 4] & (0x8000 >> (v & 15)) != 0)
        .collect();
    let mut seq = Vec::with_capacity(data.len() + 1);
    let mut run = 0;
    for (i, &p) in order.iter().enumerate() {
        if p == 0 {
            bits.put(24, i as u64)
        }
        let v = data[if p == 0 {
            data.len() - 1
        } else {
            p as usize - 1
        }];
        if v == symbols[0] {
            run += 1;
            continue;
        }
        zeros(&mut seq, run);
        run = 0;
        let index = symbols.iter().position(|&s| s == v).expect("BWT alphabet");
        move_front(&mut symbols, index);
        seq.push(index as u16 + 1)
    }
    zeros(&mut seq, run);
    seq.push(symbols.len() as u16 + 1);
    bits.put(16, groups);
    for v in mask {
        if v != 0 {
            bits.put(16, v as u64)
        }
    }
    (seq, symbols.len() + 2)
}
fn entropy(bits: &mut Bits, seq: &[u16], count: usize) {
    let (costs, selectors) = tables::train(seq, count);
    bits.put(3, costs.len() as u64);
    bits.put(15, selectors.len() as u64);
    let mut order = [0, 1, 2, 3, 4, 5];
    for &i in &selectors {
        let at = order.iter().position(|&v| v == i).expect("selector");
        move_front(&mut order, at);
        bits.put(at as u8 + 1, (1 << at + 1) - 2)
    }
    let mut codes = Vec::new();
    for table in &costs {
        let mut prev = table[0];
        bits.put(5, prev as u64);
        for &v in table {
            while v > prev {
                bits.put(2, 2);
                prev += 1
            }
            while v < prev {
                bits.put(2, 3);
                prev -= 1
            }
            bits.put(1, 0)
        }
        codes.push(tables::canonical(table))
    }
    for (group, i) in seq.chunks(GROUP).zip(selectors) {
        for &v in group {
            let j = v as usize;
            bits.put(costs[i][j], codes[i][j] as u64)
        }
    }
}
#[derive(Default)]
struct Queue(std::collections::VecDeque<std::thread::JoinHandle<Bits>>);
impl Drop for Queue {
    fn drop(&mut self) {
        // Ошибка записи не должна оставлять работу в фоне.
        for job in self.0.drain(..) {
            let _ = job.join();
        }
    }
}
/// Записывает BZip2 с размером блока от 100 до 900 тысяч байтов.
pub struct Encoder<W> {
    out: W,
    limit: usize,
    workers: usize,
    queue: Queue,
    data: Vec<u8>,
    bits: Bits,
    total: u32,
    crc: u32,
    run: usize,
    last: u8,
}
impl<W: Write> Encoder<W> {
    /// Уровень определяет максимальный размер блока.
    pub fn new(out: W, level: u32) -> Self {
        let level = level.clamp(1, 9);
        Self {
            out,
            workers: std::thread::available_parallelism()
                .map_or(1, usize::from)
                .min(6),
            queue: Default::default(),
            limit: level as usize * 100000 - 20,
            data: Vec::new(),
            bits: Bits {
                data: vec![66, 90, 104, 48 + level as u8],
                bits: 0,
                n: 0,
            },
            total: 0,
            crc: !0,
            run: 0,
            last: 0,
        }
    }
    fn drain(&mut self) -> io::Result<()> {
        self.out.write_all(&self.bits.data)?;
        self.bits.data.clear();
        Ok(())
    }
    fn end_run(&mut self) -> io::Result<()> {
        if self.run == 0 {
            return Ok(());
        }
        self.data
            .resize(self.data.len() + self.run.min(4), self.last);
        if self.run >= 4 {
            self.data.push((self.run - 4) as u8)
        }
        self.run = 0;
        if self.data.len() >= self.limit {
            self.block()?
        }
        Ok(())
    }
    fn block(&mut self) -> io::Result<()> {
        if self.data.is_empty() {
            return Ok(());
        }
        let crc = !self.crc;
        self.total = self.total.rotate_left(1) ^ crc;
        self.crc = !0;
        let data = std::mem::take(&mut self.data);
        let inline = data.len() < self.limit && self.queue.0.is_empty();
        let work = move || {
            let mut bits = Bits {
                data: vec![],
                bits: 0,
                n: 0,
            };
            bits.put(48, BLOCK);
            bits.put(32, crc as u64);
            bits.put(1, 0);
            let (seq, count) = transform(&mut bits, &data);
            entropy(&mut bits, &seq, count);
            bits
        };
        if self.workers == 1 || inline {
            self.merge(work())
        } else {
            self.queue
                .0
                .push_back(std::thread::Builder::new().spawn(work)?);
            if self.queue.0.len() >= self.workers {
                self.join_one()?
            }
            Ok(())
        }
    }
    fn join_one(&mut self) -> io::Result<()> {
        if let Some(job) = self.queue.0.pop_front() {
            self.merge(
                job.join()
                    .map_err(|_| io::Error::other("BZip2 worker failed"))?,
            )?
        }
        Ok(())
    }
    // Границы блоков BZip2 не выровнены по байтам. Неполный байт
    // дописывается без промежуточного заполнения нулями.
    fn merge(&mut self, b: Bits) -> io::Result<()> {
        if self.bits.n == 0 {
            self.bits.data.extend_from_slice(&b.data)
        } else {
            for v in b.data {
                self.bits.put(8, v as u64)
            }
        }
        self.bits.put(b.n, b.bits & ((1 << b.n) - 1));
        self.drain()
    }
    /// Завершает последнюю серию, блок и контрольную сумму кадра.
    pub fn finish(mut self) -> io::Result<W> {
        self.end_run()?;
        self.block()?;
        while !self.queue.0.is_empty() {
            self.join_one()?
        }
        self.bits.put(48, END);
        self.bits.put(32, self.total as u64);
        if self.bits.n != 0 {
            self.bits.put(8 - self.bits.n, 0)
        }
        self.drain()?;
        self.out.flush()?;
        Ok(self.out)
    }
}
impl<W: Write> Write for Encoder<W> {
    fn write(&mut self, bytes: &[u8]) -> io::Result<usize> {
        for &v in bytes {
            if self.last != v || self.run == 255 {
                self.end_run()?;
                self.last = v
            }
            self.run += 1;
            self.crc = update(self.crc, v)
        }
        Ok(bytes.len())
    }
    fn flush(&mut self) -> io::Result<()> {
        while !self.queue.0.is_empty() {
            self.join_one()?
        }
        self.drain()?;
        self.out.flush()
    }
}
