//! Адаптивный декодер LZ и литералов ранних RAR. Одна история на группу
//! Solid, ограниченная 64 КиБ после завершения очередной записи.
mod codes;
pub(super) mod password;
use super::huffman::Bits;
use anyhow::{Result, ensure};
use codes::{Order, length, symbol};

fn smooth(total: &mut usize, x: usize, shift: u32) {
    *total += x;
    *total -= *total >> shift;
}

pub(super) struct Decoder {
    history: Vec<u8>,
    flags: Order,
    literals: Order,
    positions: Order,
    near: [u8; 256],
    avg_pos: usize,
    avg_lit: usize,
    avg_short: usize,
    avg_len: usize,
    trend: usize,
    cutoff: usize,
    scores: [usize; 2],
    recent: [usize; 4],
    last: (usize, usize),
    consecutive: usize,
    toggle: bool,
}

impl Default for Decoder {
    fn default() -> Self {
        let mut positions = Order::new(false);
        positions.normalize();
        Self {
            history: Vec::new(),
            flags: Order::new(true),
            literals: Order::new(false),
            positions,
            near: std::array::from_fn(|i| i as u8),
            avg_pos: 0,
            avg_lit: 0x3500,
            avg_short: 0,
            avg_len: 0,
            trend: 0,
            cutoff: 8193,
            scores: [128, 128],
            recent: [0; 4],
            last: (0, 0),
            consecutive: 0,
            toggle: false,
        }
    }
}

#[derive(Default)]
struct Mode {
    flags: u8,
    left: usize,
    text: bool,
    repeats: usize,
}
impl Decoder {
    fn flag(&mut self, b: &mut Bits, m: &mut Mode) -> Result<bool> {
        if m.left == 0 {
            let id = symbol(b, 2)?;
            ensure!(id < 256, "invalid RAR1 flags");
            m.flags = self.flags.promote(id, 255);
            m.left = 8;
        }
        let bit = m.flags & 128 != 0;
        m.left -= 1;
        m.flags <<= 1;
        Ok(bit)
    }
    fn score(&mut self, kind: usize) {
        self.scores[kind] += 16;
        if self.scores[kind] > 255 {
            self.scores[kind] = 144;
            self.scores[kind ^ 1] /= 2;
        }
    }
    fn copy(&mut self, d: usize, n: usize) -> Result<()> {
        ensure!(n > 0 && n <= 512 && d <= 65536, "invalid RAR1 reference");
        let start = self.history.len();
        if d == 0 || d > start {
            self.history.resize(start + n, 0)
        } else {
            for i in start..start + n {
                self.history.push(self.history[i - d]);
            }
        }
        Ok(())
    }
    fn remember(&mut self, d: usize, n: usize) -> Result<()> {
        self.recent.rotate_right(1);
        self.recent[0] = d;
        self.last = (d, n);
        self.copy(d, n)
    }
    fn nearby(&mut self, b: &mut Bits, m: &mut Mode) -> Result<()> {
        if m.repeats == 2 {
            if b.get(1)? == 1 {
                return self.copy(self.last.0, self.last.1);
            }
            m.repeats = 0;
        }
        let token = codes::short(b, self.avg_short >= 37, self.toggle)?;
        if token == 9 {
            m.repeats += 1;
            return self.copy(self.last.0, self.last.1);
        }
        m.repeats = 0;
        match token {
            14 => {
                let n = length(b, true)? + 5;
                let d = b.get(15)? + 32768;
                self.last = (d, n);
                self.copy(d, n)
            }
            10..=13 => {
                let d = self.recent[token - 10];
                let n = length(b, false)? + 2;
                if token == 10 && n == 257 {
                    self.toggle = !self.toggle;
                    return Ok(());
                }
                self.remember(d, n + usize::from(d > 256) + usize::from(d >= self.cutoff))
            }
            _ => {
                smooth(&mut self.avg_short, token, 4);
                let at = symbol(b, 2)? & 255;
                let d = self.near[at] as usize + 1;
                self.near.swap(at, at.saturating_sub(1));
                self.remember(d, token + 2)
            }
        }
    }
    fn distant(&mut self, b: &mut Bits) -> Result<()> {
        self.score(1);
        let previous = self.avg_len;
        let n = if previous >= 64 {
            length(b, previous >= 122)?
        } else if b.peek(8) == 0 {
            b.get(16)?
        } else {
            let mut n = 0;
            while b.get(1)? == 0 {
                n += 1
            }
            n
        };
        smooth(&mut self.avg_len, n, 5);
        let model = [0x700, 0x2900].partition_point(|&v| self.avg_pos >= v);
        let rank = symbol(b, model)?;
        smooth(&mut self.avg_pos, rank, 8);
        let d = 128 * self.positions.promote(rank & 255, 255) as usize + b.get(7)?;
        let size = n + 3 + usize::from(d >= self.cutoff) + 8 * usize::from(d <= 256);
        let far = self.trend > 176 || (self.avg_lit >= 0x2a00 && previous < 64);
        if n == 0 && d <= self.cutoff {
            smooth(&mut self.trend, 1, 8)
        } else if !matches!(n, 1 | 4) {
            self.trend = self.trend.saturating_sub(1)
        }
        self.cutoff = if far { 0x7f00 } else { 0x2001 };
        self.remember(d, size)
    }
    fn literal(&mut self, b: &mut Bits, m: &mut Mode) -> Result<()> {
        let model = [0xe00, 0x3600, 0x5e00, 0x7600].partition_point(|&v| self.avg_lit >= v);
        let escape = b.peek(4) == 0;
        let mut at = symbol(b, model)? & 255;
        if m.text {
            if at == 0 && escape {
                if b.get(1)? != 0 {
                    m.text = false;
                    self.consecutive = 0;
                    return Ok(());
                }
                let n = b.get(1)? + 3;
                let d = symbol(b, 2)? * 32 + b.get(5)?;
                return self.copy(d, n);
            }
            at = (at + 255) & 255;
        } else {
            m.text = self.consecutive >= 16 && m.left == 0;
            self.consecutive += 1;
        }
        self.score(0);
        smooth(&mut self.avg_lit, at, 8);
        self.history.push(self.literals.promote(at, 161));
        Ok(())
    }
    /// Возвращает ровно заявленную длину, сохраняя хвост последней
    /// ссылки для следующей записи Solid. Сумму сверяет вызывающий код.
    pub(super) fn decode(&mut self, data: &[u8], size: usize, solid: bool) -> Result<Vec<u8>> {
        if !solid {
            *self = Self::default()
        }
        if size == 0 {
            return Ok(vec![]);
        }
        let mut b = Bits::new(data, 8)?;
        let mut mode = Mode::default();
        let start = self.history.len();
        while self.history.len() - start < size {
            if self.history.len().is_multiple_of(65536) {
                crate::control::checkpoint()?
            }
            if mode.text {
                self.literal(&mut b, &mut mode)?;
                continue;
            }
            let primary = self.flag(&mut b, &mut mode)?;
            if !primary && !self.flag(&mut b, &mut mode)? {
                self.consecutive = 0;
                self.nearby(&mut b, &mut mode)?;
            } else if primary == (self.scores[1] > self.scores[0]) {
                self.consecutive = 0;
                self.distant(&mut b)?;
            } else {
                self.literal(&mut b, &mut mode)?
            }
        }
        let out = self.history[start..start + size].to_vec();
        self.history
            .drain(..self.history.len().saturating_sub(65536));
        Ok(out)
    }
}
