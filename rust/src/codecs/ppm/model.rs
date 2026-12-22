//! Обновление дерева контекстов PPMd-H. Переходы к ещё не созданным
//! контекстам ссылаются на историю. Память выделяется по мере появления данных.
use super::{Context, Model, Next, Symbol};
use anyhow::{Context as _, Result, ensure};

impl Context {
    fn find(&self, byte: u8) -> Result<usize> {
        self.stats
            .iter()
            .position(|s| s.byte == byte)
            .context("missing PPM symbol")
    }
    pub(super) fn increment(&mut self, mut at: usize, direct: bool, keep: bool) -> Result<usize> {
        self.sum += 4;
        self.stats[at].freq += 4;
        if direct && at > 0 {
            if self.stats[at].freq <= self.stats[at - 1].freq {
                return Ok(at);
            }
            self.stats.swap(at, at - 1);
            at -= 1;
        }
        if self.stats[at].freq <= 124 {
            return Ok(at);
        }
        self.stats[..=at].rotate_right(1);
        let mut escape = self
            .sum
            .checked_sub(self.stats.iter().map(|s| s.freq).sum())
            .context("invalid PPM weights")?;
        self.stats[0].freq += 4;
        for s in &mut self.stats {
            s.freq = (s.freq + u32::from(keep)) / 2;
        }
        self.stats.sort_by_key(|s| std::cmp::Reverse(s.freq));
        while self.stats.last().is_some_and(|s| s.freq == 0) {
            self.stats.pop();
            escape += 1;
        }
        if self.stats.len() == 1 {
            loop {
                self.stats[0].freq = self.stats[0].freq.div_ceil(2);
                escape /= 2;
                if escape <= 1 {
                    break;
                }
            }
        }
        self.sum = self.stats.iter().map(|s| s.freq).sum::<u32>() + escape.div_ceil(2);
        Ok(0)
    }
    fn reinforce(&mut self, byte: u8) -> Result<()> {
        let mut at = self.find(byte)?;
        if self.stats.len() == 1 {
            if self.stats[0].freq < 32 {
                self.stats[0].freq += 1
            }
        } else {
            if at > 0 && self.stats[at].freq >= self.stats[at - 1].freq {
                self.stats.swap(at, at - 1);
                at -= 1;
            }
            if self.stats[at].freq < 115 {
                self.stats[at].freq += 2;
                self.sum += 2
            }
        }
        Ok(())
    }
}

impl Model {
    fn charge(&mut self, n: usize) -> Result<()> {
        self.budget = self
            .budget
            .checked_sub(n)
            .context("PPMd model memory budget exceeded")?;
        Ok(())
    }
    fn resolve(&mut self, mut id: usize, at: usize, pos: usize) -> Result<usize> {
        let mut pending = Vec::new();
        if self.fall != 0 {
            pending.push((id, at))
        }
        while let Some(parent) = self.nodes[id].suffix {
            id = parent;
            let i = self.nodes[id].find(self.previous)?;
            match self.nodes[id].stats[i].next {
                Next::Context(c) => {
                    id = c;
                    break;
                }
                Next::Text(p) if p == pos => pending.push((id, i)),
                _ => anyhow::bail!("broken PPM successor"),
            }
        }
        if pending.is_empty() {
            return Ok(id);
        }
        let byte = *self.text.get(pos).context("invalid PPM history")?;
        let c = &self.nodes[id];
        let f = c.stats[c.find(byte)?].freq;
        let freq = if c.stats.len() == 1 {
            f
        } else {
            let k = f - 1;
            let other = c
                .sum
                .checked_sub(c.stats.len() as u32 + k)
                .context("PPM total")?;
            ensure!(other != 0);
            if 2 * k <= other {
                1 + u32::from(5 * k > other)
            } else {
                2 + (2 * k + other - 1) / (2 * other)
            }
        };
        for (node, index) in pending.into_iter().rev() {
            self.charge(std::mem::size_of::<Context>() + std::mem::size_of::<Symbol>())?;
            let next = self.nodes.len();
            self.pool.context(self.text.len())?;
            self.nodes.push(Context {
                address: 0,
                suffix: Some(id),
                stats: vec![Symbol {
                    byte,
                    freq,
                    next: Next::Text(pos + 1),
                }],
                sum: freq + 1,
            });
            self.nodes[node].stats[index].next = Next::Context(next);
            id = next;
        }
        Ok(id)
    }
    pub(super) fn advance(&mut self, min: usize, at: usize) -> Result<u8> {
        let value = self.nodes[min].stats[at].byte;
        match self.update(min, at) {
            Err(e) if e.is::<super::pool::Restart>() => {
                let mark = self.mark;
                *self = Self::new(self.order, self.memory);
                self.mark = mark;
                Ok(value)
            }
            result => result,
        }
    }
    fn update(&mut self, min: usize, at: usize) -> Result<u8> {
        let s = self.nodes[min].stats[at];
        self.previous = s.byte;
        if self.fall == 0
            && let Next::Context(id) = s.next
        {
            self.active = id;
            return Ok(s.byte);
        }
        if s.freq < 31
            && let Some(parent) = self.nodes[min].suffix
        {
            self.nodes[parent].reinforce(s.byte)?;
        }
        if self.fall == 0 {
            let Next::Text(pos) = s.next else {
                anyhow::bail!("missing PPM history")
            };
            self.active = self.resolve(min, at, pos)?;
            self.nodes[min].stats[at].next = Next::Context(self.active);
            return Ok(s.byte);
        }
        self.charge(1)?;
        self.text.push(s.byte);
        if self.text.len() >= self.pool.text_limit() {
            return Err(super::pool::Restart.into());
        }
        let mut next = Next::Text(self.text.len());
        let mut branch = self.active;
        self.active = match s.next {
            Next::Empty => {
                self.nodes[min].stats[at].next = next;
                min
            }
            Next::Text(pos) => self.resolve(min, at, pos)?,
            Next::Context(id) => id,
        };
        if s.next != Next::Empty {
            self.fall -= 1;
            if self.fall == 0 {
                next = Next::Context(self.active);
                if branch != min {
                    self.text.pop();
                    self.budget += 1;
                }
            }
        }
        if branch == min {
            return Ok(s.byte);
        }
        let count = self.nodes[min].stats.len() as u32;
        let escape = self.nodes[min]
            .sum
            .checked_sub(count + s.freq - 1)
            .context("PPM frequency")?;
        while branch != min {
            self.charge(std::mem::size_of::<Symbol>())?;
            let c = &mut self.nodes[branch];
            let n = c.stats.len() as u32;
            ensure!(n < 256);
            self.pool
                .resize(&mut c.address, n as usize, n as usize + 1, self.text.len())?;
            if n == 1 {
                let v = &mut c.stats[0].freq;
                *v = if *v < 30 { *v * 2 } else { 120 };
                c.sum = *v + self.escape + u32::from(count > 3);
            } else {
                c.sum += u32::from(2 * n < count) + 2 * u32::from(4 * n <= count && c.sum <= 8 * n);
            }
            let strength = 2 * (c.sum + 6) * s.freq;
            let unit = escape + c.sum;
            let freq = if strength < 6 * unit {
                c.sum += 3;
                1 + u32::from(strength > unit) + u32::from(strength >= 4 * unit)
            } else {
                let f = 4
                    + u32::from(strength >= 9 * unit)
                    + u32::from(strength >= 12 * unit)
                    + u32::from(strength >= 15 * unit);
                c.sum += f;
                f
            };
            c.stats.push(Symbol {
                byte: s.byte,
                freq,
                next,
            });
            branch = c.suffix.context("invalid PPM tree")?;
        }
        Ok(s.byte)
    }
}
