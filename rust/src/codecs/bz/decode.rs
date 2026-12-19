//! Последовательное декодирование BZip2. Обратный BWT занимает одно слово
//! на позицию. Длинные серии выдаются частями без расширения всего блока.
use super::*;
use std::io::{BufReader, Read};
struct Bits<R> {
    r: BufReader<R>,
    bits: u64,
    n: u8,
}
impl<R: Read> Bits<R> {
    fn get(&mut self, n: u8) -> io::Result<u32> {
        while self.n < n {
            let mut v = [0];
            self.r.read_exact(&mut v)?;
            self.bits = self.bits << 8 | v[0] as u64;
            self.n += 8
        }
        self.n -= n;
        Ok(((self.bits >> self.n) & ((1u64 << n) - 1)) as u32)
    }
}
struct Tree {
    fast: [u16; 1024],
    min: u8,
    base: [i32; 21],
    end: [i32; 21],
    symbols: Vec<usize>,
}
impl Tree {
    fn parse(r: &mut Bits<impl Read>, count: usize) -> io::Result<Self> {
        let mut lengths = Vec::with_capacity(count);
        let mut len = r.get(5)? as i32;
        for _ in 0..count {
            loop {
                if !(1..=20).contains(&len) {
                    return Err(invalid());
                }
                if r.get(1)? == 0 {
                    break;
                }
                len += 1 - 2 * r.get(1)? as i32
            }
            lengths.push(len as usize)
        }
        let mut t = Self {
            fast: [0; 1024],
            min: 21,
            base: [0; 21],
            end: [0; 21],
            symbols: Vec::with_capacity(count),
        };
        let mut code = 0;
        for n in 1..=20 {
            code *= 2;
            t.base[n] = code - t.symbols.len() as i32;
            for (i, &l) in lengths.iter().enumerate() {
                if n == l {
                    t.min = t.min.min(l as u8);
                    if n <= 10 {
                        if code >= 1 << n {
                            return Err(invalid());
                        }
                        t.fast[(code as usize) << (10 - n)..(code as usize + 1) << (10 - n)]
                            .fill(((i as u16) << 4) | n as u16);
                    }
                    t.symbols.push(i);
                    code += 1
                }
            }
            if code > 1 << n {
                return Err(invalid());
            }
            t.end[n] = code;
        }
        Ok(t)
    }
    fn symbol(&self, r: &mut Bits<impl Read>) -> io::Result<usize> {
        let prefix = r.get(10)?;
        let hit = self.fast[prefix as usize];
        if hit != 0 {
            r.n += 10 - (hit & 15) as u8;
            return Ok((hit >> 4) as usize);
        }
        r.n += 10;
        let mut n = self.min as usize;
        let mut v = r.get(self.min)? as i32;
        while v >= self.end[n] {
            n += 1;
            if n > 20 {
                return Err(invalid());
            }
            v = 2 * v + r.get(1)? as i32
        }
        self.symbols
            .get((v - self.base[n]) as usize)
            .copied()
            .ok_or_else(invalid)
    }
}
fn inverse(r: &mut Bits<impl Read>, limit: usize, tt: &mut Vec<u32>) -> io::Result<()> {
    let groups = r.get(16)?;
    let mut mtf = Vec::with_capacity(256);
    for i in 0..16 {
        if groups & (0x8000 >> i) != 0 {
            let mask = r.get(16)?;
            for j in 0..16 {
                if mask & (0x8000 >> j) != 0 {
                    mtf.push((16 * i + j) as u8)
                }
            }
        }
    }
    let count = r.get(3)? as usize;
    let n = r.get(15)? as usize;
    if mtf.is_empty() || !(2..=6).contains(&count) || n == 0 || n > 18002 {
        return Err(invalid());
    }
    let mut order = [0, 1, 2, 3, 4, 5];
    let mut selectors = Vec::with_capacity(n);
    for _ in 0..n {
        let mut i = 0;
        while r.get(1)? != 0 {
            i += 1;
            if i >= count {
                return Err(invalid());
            }
        }
        selectors.push(move_front(&mut order, i))
    }
    let tables = (0..count)
        .map(|_| Tree::parse(r, mtf.len() + 2))
        .collect::<io::Result<Vec<_>>>()?;
    tt.clear();
    let mut freq = [0usize; 256];
    let mut weight = 1;
    let mut done = false;
    'groups: for i in selectors {
        for _ in 0..GROUP {
            let sym = tables[i].symbol(r)?;
            if sym == mtf.len() + 1 {
                done = true;
                break 'groups;
            }
            let (v, amount) = if sym <= 1 {
                let size = (sym + 1) * weight;
                weight *= 2;
                (mtf[0], size)
            } else {
                weight = 1;
                (move_front(&mut mtf, sym - 1), 1)
            };
            if amount > limit - tt.len() {
                return Err(invalid());
            }
            freq[v as usize] += amount;
            tt.resize(tt.len() + amount, v as u32)
        }
    }
    if !done {
        return Err(invalid());
    }
    let mut sum = 0;
    for f in &mut freq {
        let n = *f;
        *f = sum;
        sum += n
    }
    for i in 0..tt.len() {
        let f = &mut freq[tt[i] as u8 as usize];
        tt[*f] |= (i as u32) << 8;
        *f += 1
    }
    Ok(())
}
/// Декодер одного или нескольких сцепленных потоков BZip2.
pub struct Decoder<R> {
    bits: Bits<R>,
    limit: usize,
    concat: bool,
    done: bool,
    total: u32,
    expected: u32,
    crc: u32,
    tt: Vec<u32>,
    index: usize,
    left: usize,
    last: u8,
    run: u8,
    pending: usize,
}
impl<R: Read> Decoder<R> {
    /// В режиме одного кадра останавливается сразу после итоговой суммы.
    pub fn new(r: R, concat: bool) -> Self {
        Self {
            bits: Bits {
                r: BufReader::new(r),
                bits: 0,
                n: 0,
            },
            limit: 0,
            concat,
            done: false,
            total: 0,
            expected: 0,
            crc: !0,
            tt: vec![],
            index: 0,
            left: 0,
            last: 0,
            run: 0,
            pending: 0,
        }
    }
    fn next_block(&mut self) -> io::Result<bool> {
        if self.done {
            return Ok(false);
        }
        if self.limit == 0 {
            self.header()?
        }
        let r = &mut self.bits;
        loop {
            let magic = ((r.get(24)? as u64) << 24) | r.get(24)? as u64;
            let crc = r.get(32)?;
            if magic == END {
                if crc != self.total {
                    return Err(invalid());
                }
                r.n = 0;
                let mut first = [0];
                if !self.concat || r.r.read(&mut first)? == 0 {
                    self.done = true;
                    return Ok(false);
                }
                if first[0] != b'B' || r.get(16)? != 0x5a68 {
                    return Err(invalid());
                }
                self.limit = level(r.get(8)?)?;
                self.total = 0;
                continue;
            }
            if magic != BLOCK || r.get(1)? != 0 {
                return Err(invalid());
            }
            self.expected = crc;
            self.crc = !0;
            self.run = 0;
            let start = r.get(24)? as usize;
            inverse(r, self.limit, &mut self.tt)?;
            self.index = (*self.tt.get(start).ok_or_else(invalid)? >> 8) as usize;
            self.left = self.tt.len();
            return Ok(true);
        }
    }
    fn header(&mut self) -> io::Result<()> {
        if self.bits.get(24)? != 0x425a68 {
            return Err(invalid());
        }
        self.limit = level(self.bits.get(8)?)?;
        Ok(())
    }
}
fn level(n: u32) -> io::Result<usize> {
    if !(49..=57).contains(&n) {
        return Err(invalid());
    }
    Ok((n as usize - 48) * 100000)
}
impl<R: Read> Read for Decoder<R> {
    fn read(&mut self, out: &mut [u8]) -> io::Result<usize> {
        let mut pos = 0;
        while pos < out.len() {
            if self.pending > 0 {
                let n = self.pending.min(out.len() - pos);
                out[pos..pos + n].fill(self.last);
                for _ in 0..n {
                    self.crc = update(self.crc, self.last)
                }
                self.pending -= n;
                pos += n;
                continue;
            }
            if self.left == 0 {
                if !self.tt.is_empty() {
                    if self.run == 4 || !self.crc != self.expected {
                        return Err(invalid());
                    }
                    self.total = self.total.rotate_left(1) ^ self.expected;
                    self.tt.clear();
                }
                if pos != 0 || !self.next_block()? {
                    break;
                }
            }
            let pair = self.tt[self.index];
            self.index = (pair >> 8) as usize;
            self.left -= 1;
            let v = pair as u8;
            if self.run == 4 {
                self.pending = v as usize;
                self.run = 0;
                continue;
            }
            self.run = if v == self.last { self.run + 1 } else { 1 };
            self.last = v;
            out[pos] = v;
            self.crc = update(self.crc, v);
            pos += 1;
        }
        Ok(pos)
    }
}
