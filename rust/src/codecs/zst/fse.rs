//! Нормализованные частоты и переходы конечного автомата FSE.
//! Одна таблица обслуживает чтение последовательностей и весов Хаффмана.
use super::{bits::*, invalid};
use std::io;
#[derive(Clone, Copy, Default)]
pub(super) struct Entry {
    pub sym: usize,
    pub bits: usize,
    pub base: usize,
}
#[derive(Default)]
pub(super) struct Table {
    pub log: usize,
    pub states: Vec<Entry>,
}
impl Table {
    pub fn constant(sym: usize) -> Self {
        Self {
            log: 0,
            states: vec![Entry {
                sym,
                ..Entry::default()
            }],
        }
    }
    pub fn build(log: usize, freq: &[i16]) -> io::Result<Self> {
        let size = 1usize << log;
        if freq
            .iter()
            .map(|v| v.unsigned_abs() as usize)
            .sum::<usize>()
            != size
        {
            return Err(invalid());
        }
        let mut states = vec![Entry::default(); size];
        let mut high = size;
        let mut next = [0usize; 256];
        for (i, &v) in freq.iter().enumerate() {
            if v < 0 {
                high -= 1;
                states[high].sym = i
            }
            next[i] = v.unsigned_abs() as usize;
        }
        let step = (size >> 1) + (size >> 3) + 3;
        let mut pos = 0;
        for (sym, &v) in freq.iter().enumerate() {
            for _ in 0..v {
                states[pos].sym = sym;
                loop {
                    pos = (pos + step) & (size - 1);
                    if pos < high {
                        break;
                    }
                }
            }
        }
        for state in &mut states {
            let v = &mut next[state.sym];
            let bits = log - v.ilog2() as usize;
            state.bits = bits;
            state.base = (*v << bits) - size;
            *v += 1;
        }
        Ok(Self { log, states })
    }
    pub fn parse(src: &mut &[u8], max: usize, max_log: usize) -> io::Result<Self> {
        let mut r = Forward { bytes: src, pos: 0 };
        let log = r.read(4)? + 5;
        if log > max_log {
            return Err(invalid());
        }
        let mut left = 1usize << log;
        let mut freq = Vec::new();
        while left > 0 {
            if freq.len() > max {
                return Err(invalid());
            }
            let width = (left + 1).ilog2() as usize;
            let split = (2 << width) - left - 2;
            let mut raw = r.read(width)?;
            if raw >= split {
                raw += r.read(1)? << width;
                if raw >= 1 << width {
                    raw -= split
                }
            }
            let v = raw as i16 - 1;
            left = left
                .checked_sub(v.unsigned_abs() as usize)
                .ok_or_else(invalid)?;
            freq.push(v);
            if v == 0 {
                loop {
                    let skip = r.read(2)?;
                    if skip + freq.len() > max {
                        return Err(invalid());
                    }
                    freq.resize(freq.len() + skip, 0);
                    if skip != 3 {
                        break;
                    }
                }
            }
        }
        take(src, r.pos.div_ceil(8))?;
        Self::build(log, &freq)
    }
    pub fn weights(src: &mut &[u8]) -> io::Result<Vec<u8>> {
        let table = Self::parse(src, 12, 6)?;
        let mut r = Reverse::new(src)?;
        let mut indices = [r.read(table.log)?, r.read(table.log)?];
        let mut result = Vec::new();
        for i in 0..255 {
            let s = table.states[indices[i & 1]];
            result.push(s.sym as u8);
            if r.left < s.bits {
                result.push(table.states[indices[(i + 1) & 1]].sym as u8);
                return Ok(result);
            }
            indices[i & 1] = s.base + r.read(s.bits)?
        }
        Err(invalid())
    }
}
pub(super) const LL: [i16; 36] = [
    4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 2, 1, 1, 1, 1, 1,
    -1, -1, -1, -1,
];
pub(super) const ML: [i16; 53] = [
    1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1, -1, -1,
];
pub(super) const OF: [i16; 29] = [
    1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1,
];
