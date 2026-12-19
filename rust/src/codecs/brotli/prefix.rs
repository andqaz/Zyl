//! Канонические префиксные коды Brotli. Быстрая таблица покрывает первые
//! восемь бит. Длинные коды хранятся в компактном списке по длине.
use super::{ORDER, bits::Bits, invalid};
use std::io::Result;

pub(super) struct Tree {
    fast: Vec<(u16, u8)>,
    first: [usize; 16],
    base: [usize; 16],
    counts: [usize; 16],
    symbols: Vec<u16>,
}
impl Tree {
    fn build(lens: &[u8]) -> Result<Self> {
        let mut tree = Self {
            fast: vec![],
            first: [0; 16],
            base: [0; 16],
            counts: [0; 16],
            symbols: vec![],
        };
        for &n in lens {
            if n != 0 {
                tree.counts[n as usize] += 1
            }
        }
        let n: usize = tree.counts.iter().sum();
        if n == 1 {
            tree.fast.push((
                lens.iter().position(|&v| v != 0).ok_or_else(invalid)? as u16,
                0,
            ));
            return Ok(tree);
        }
        tree.fast.resize(256, (0, 0));
        tree.symbols.resize(n, 0);
        for k in 1..=15 {
            tree.first[k] = (tree.first[k - 1] + tree.counts[k - 1]) * 2;
            tree.base[k] = tree.base[k - 1] + tree.counts[k - 1];
        }
        if tree.first[15] + tree.counts[15] != 32768 {
            return Err(invalid());
        }
        let mut next = tree.base;
        for (sym, &len) in lens.iter().enumerate() {
            let k = len as usize;
            if k == 0 {
                continue;
            }
            tree.symbols[next[k]] = sym as u16;
            if k <= 8 {
                let code = tree.first[k] + next[k] - tree.base[k];
                let rev = code.reverse_bits() >> (usize::BITS - k as u32);
                for at in (rev..256).step_by(1 << k) {
                    tree.fast[at] = (sym as u16, len)
                }
            }
            next[k] += 1;
        }
        Ok(tree)
    }
    pub fn symbol(&self, r: &mut Bits) -> Result<usize> {
        if self.fast.len() == 1 {
            return Ok(self.fast[0].0 as usize);
        }
        let (sym, n) = self.fast[r.peek(8)];
        if n > 0 {
            r.skip(n as usize)?;
            return Ok(sym as usize);
        }
        let word = (r.peek(15) as u16).reverse_bits();
        for k in 9..=15 {
            let offset = ((word >> (16 - k)) as usize).wrapping_sub(self.first[k]);
            if offset < self.counts[k] {
                r.skip(k)?;
                return Ok(self.symbols[self.base[k] + offset] as usize);
            }
        }
        Err(invalid())
    }
    pub fn read(r: &mut Bits, size: usize) -> Result<Self> {
        let skip = r.get(2)?;
        let mut lens = vec![0u8; size];
        if skip == 1 {
            let count = r.get(2)? + 1;
            let width = (size - 1).ilog2() as usize + 1;
            let mut symbols = [0; 4];
            for v in &mut symbols[..count] {
                *v = r.get(width)?;
            }
            let pattern = match count {
                1 | 2 => [1, 1, 0, 0],
                3 => [1, 2, 2, 0],
                _ if r.get(1)? == 1 => [1, 2, 3, 3],
                _ => [2; 4],
            };
            for i in 0..count {
                let x = lens.get_mut(symbols[i]).ok_or_else(invalid)?;
                if *x != 0 {
                    return Err(invalid());
                }
                *x = pattern[i];
            }
            return Self::build(&lens);
        }
        let mut small = [0u8; 18];
        let mut used = 0;
        for &id in &ORDER[skip..] {
            let k = match r.get(2)? {
                0 => 0,
                1 => 4,
                2 => 3,
                _ if r.get(1)? == 0 => 2,
                _ if r.get(1)? == 0 => 1,
                _ => 5,
            };
            small[id] = k;
            if k != 0 {
                used += 32 >> k;
            }
            if used >= 32 {
                break;
            }
        }
        let lengths = Self::build(&small)?;
        let (mut at, mut space, mut previous, mut repeat, mut last) =
            (0, 32768usize, 8u8, 0usize, 0);
        while space > 0 && at < size {
            let s = lengths.symbol(r)?;
            let (v, n) = if s <= 15 {
                repeat = 0;
                if s != 0 {
                    previous = s as u8
                }
                (s as u8, 1)
            } else {
                let width = if s == 16 { 2 } else { 3 };
                let old = if last == s { repeat } else { 0 };
                repeat = 3 + r.get(width)? + if old == 0 { 0 } else { (old - 2) << width };
                (if s == 16 { previous } else { 0 }, repeat - old)
            };
            last = s;
            if at + n > size {
                return Err(invalid());
            }
            if v != 0 {
                space = space.checked_sub(n << (15 - v)).ok_or_else(invalid)?;
            }
            lens[at..at + n].fill(v);
            at += n;
        }
        if space != 0 {
            return Err(invalid());
        }
        Self::build(&lens)
    }
}
