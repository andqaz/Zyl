//! Модель LZMA для одиночного потока и секций LZMA2. Деревья
//! длин, расстояний, литералов и четырёх повторов общие для обоих направлений.
#[path = "price.rs"]
mod price;
use super::range::Range;
use anyhow::{Result, ensure};

#[inline(always)]
fn tree<R: Range>(r: &mut R, p: &mut [u16], bits: u32, value: u32, reverse: bool) -> Result<u32> {
    let mut index = 1;
    let mut decoded = 0;
    for i in 0..bits {
        let shift = if reverse { i } else { bits - 1 - i };
        let b = r.bit(&mut p[index], (value >> shift) & 1)?;
        index = index * 2 + b as usize;
        decoded |= b << shift;
    }
    Ok(decoded)
}
struct Length {
    choice: [u16; 2],
    low: [[u16; 8]; 16],
    mid: [[u16; 8]; 16],
    high: [u16; 256],
}
impl Length {
    fn new() -> Self {
        Self {
            choice: [1024; 2],
            low: [[1024; 8]; 16],
            mid: [[1024; 8]; 16],
            high: [1024; 256],
        }
    }
    #[inline(always)]
    fn code<R: Range>(&mut self, r: &mut R, ps: usize, n: u32) -> Result<usize> {
        let value = n.saturating_sub(2);
        let len = if r.bit(&mut self.choice[0], (value >= 8) as u32)? == 0 {
            tree(r, &mut self.low[ps], 3, value, false)?
        } else if r.bit(&mut self.choice[1], (value >= 16) as u32)? == 0 {
            8 + tree(r, &mut self.mid[ps], 3, value, false)?
        } else {
            16 + tree(r, &mut self.high, 8, value.wrapping_sub(16), false)?
        };
        Ok(len as usize + 2)
    }
}
pub(super) struct Model {
    pub props: u8,
    lc: usize,
    lp: usize,
    pb: usize,
    state: usize,
    pub reps: [usize; 4],
    matches: [[u16; 16]; 12],
    short: [[u16; 16]; 12],
    rep: [[u16; 4]; 12],
    normal: Length,
    repeat: Length,
    slots: [[u16; 64]; 4],
    extra: [[u16; 32]; 10],
    align: [u16; 16],
    literals: Vec<[u16; 768]>,
}
impl Model {
    pub fn new(props: u8, second: bool) -> Result<Self> {
        let lc = (props % 9) as usize;
        let lp = (props / 9 % 5) as usize;
        let pb = props / 45;
        ensure!(
            pb <= 4 && (!second || lc + lp <= 4),
            "unsupported LZMA properties"
        );
        Ok(Self {
            props,
            lc,
            lp: (1 << lp) - 1,
            pb: (1 << pb) - 1,
            state: 0,
            reps: [1; 4],
            matches: [[1024; 16]; 12],
            short: [[1024; 16]; 12],
            rep: [[1024; 4]; 12],
            normal: Length::new(),
            repeat: Length::new(),
            slots: [[1024; 64]; 4],
            extra: [[1024; 32]; 10],
            align: [1024; 16],
            literals: vec![[1024; 768]; 1 << (lc + lp)],
        })
    }
    #[inline(always)]
    fn distance<R: Range>(&mut self, r: &mut R, len: usize, d: u32) -> Result<u32> {
        let slot = if d < 4 {
            d
        } else {
            let high = 31 - d.leading_zeros();
            (high << 1) | ((d >> (high - 1)) & 1)
        };
        let s = tree(r, &mut self.slots[(len - 2).min(3)], 6, slot, false)?;
        if s < 4 {
            return Ok(s);
        }
        let bits = (s >> 1) - 1;
        let mut value = (2 + (s & 1)) << bits;
        if s < 14 {
            value |= tree(r, &mut self.extra[s as usize - 4], bits, d, true)?;
        } else {
            value |= r.direct_bits(bits - 4, d >> 4)? << 4;
            value |= tree(r, &mut self.align, 4, d, true)?;
        }
        Ok(value)
    }
    /// Возвращает длину и расстояние. При нулевом расстоянии первое поле
    /// хранит литерал, а нулевая длина с ненулевым расстоянием означает EOS.
    pub fn symbol<R: Range>(
        &mut self,
        r: &mut R,
        history: &[u8],
        len: usize,
        dist: usize,
        byte: u8,
    ) -> Result<(usize, usize)> {
        let pos = history.len();
        let ps = pos & self.pb;
        let state = self.state;
        if r.bit(&mut self.matches[state][ps], (dist != 0) as u32)? == 0 {
            let prev = history.last().copied().unwrap_or(0) as usize;
            let context = ((pos & self.lp) << self.lc) + (prev >> (8 - self.lc));
            let probs = &mut self.literals[context];
            let mut index = 1;
            if state < 7 {
                if let Some(value) = r.literal::<false>(probs, 0)? {
                    self.state = state.saturating_sub(3);
                    return Ok((value, 0));
                }
                for shift in (0..8).rev() {
                    let bit = r.bit(&mut probs[index], u32::from((byte >> shift) & 1))?;
                    index = index * 2 + bit as usize;
                }
                self.state = state.saturating_sub(3);
                return Ok((index - 256, 0));
            }
            let mut matched = true;
            ensure!(self.reps[0] <= pos);
            let reference = history[pos - self.reps[0]];
            if let Some(value) = r.literal::<true>(probs, reference)? {
                self.state = if state < 10 { state - 3 } else { state - 6 };
                return Ok((value, 0));
            }
            for shift in (0..8).rev() {
                let expected = ((reference >> shift) & 1) as usize;
                let offset = if matched { (expected + 1) << 8 } else { 0 };
                let bit =
                    r.bit(&mut probs[index + offset], u32::from((byte >> shift) & 1))? as usize;
                matched &= bit == expected;
                index = (index << 1) | bit;
            }
            self.state = match state {
                0..=3 => 0,
                4..=9 => state - 3,
                _ => state - 6,
            };
            return Ok((index - 256, 0));
        }
        let pick = if R::WRITE {
            self.reps.iter().position(|&x| x == dist)
        } else {
            None
        };
        let rep = &mut self.rep[state];
        let (count, offset) = if r.bit(&mut rep[0], pick.is_some() as u32)? != 0 {
            let id = pick.unwrap_or(0);
            let selected = if r.bit(&mut rep[1], (id != 0) as u32)? == 0 {
                if r.bit(&mut self.short[state][ps], (len != 1) as u32)? == 0 {
                    self.state = if state < 7 { 9 } else { 11 };
                    return Ok((1, self.reps[0]));
                }
                0
            } else if r.bit(&mut rep[2], (id != 1) as u32)? == 0 {
                1
            } else {
                2 + r.bit(&mut rep[3], (id == 3) as u32)? as usize
            };
            let d = self.reps[selected];
            if selected != 0 {
                if selected == 3 {
                    self.reps[3] = self.reps[2];
                }
                if selected >= 2 {
                    self.reps[2] = self.reps[1];
                }
                self.reps[1] = self.reps[0];
                self.reps[0] = d;
            }
            self.state = if state < 7 { 8 } else { 11 };
            (self.repeat.code(r, ps, len as u32)?, d)
        } else {
            let n = self.normal.code(r, ps, len as u32)?;
            let d = self.distance(r, n, (dist as u32).wrapping_sub(1))?;
            if d == u32::MAX {
                return Ok((0, 1));
            }
            self.reps.rotate_right(1);
            self.reps[0] = d as usize + 1;
            self.state = if state < 7 { 7 } else { 10 };
            (n, d as usize + 1)
        };
        Ok((count, offset))
    }
}
