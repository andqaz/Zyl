//! Декодирование RAR 2.x. Хранит таблицы Хаффмана, историю Solid и
//! предикторы аудиоканалов между зависимыми файлами одного архива.
use super::{
    classic_lz::extra,
    huffman::{Bits, Tree},
};
use anyhow::{Result, ensure};

#[derive(Default)]
struct Channel {
    last: u8,
    delta: i32,
    terms: [i32; 5],
    weights: [i32; 5],
    error: [u32; 11],
    samples: u32,
}

impl Channel {
    fn reconstruct(&mut self, code: usize, cross: &mut i32) -> u8 {
        let [d1, d2, d3, _, _] = self.terms;
        self.terms = [self.delta, self.delta - d1, d2, d3, *cross];
        let sum = self
            .weights
            .iter()
            .zip(self.terms)
            .map(|(k, d)| k * d)
            .sum::<i32>();
        let sample = self
            .last
            .wrapping_add((sum >> 3) as u8)
            .wrapping_sub(code as u8);
        let residual = i32::from(code as i8) * 8;
        self.error[0] += residual.unsigned_abs();
        for (j, d) in self.terms.iter().enumerate() {
            self.error[1 + 2 * j] += (residual - d).unsigned_abs();
            self.error[2 + 2 * j] += (residual + d).unsigned_abs();
        }
        self.delta = i32::from(sample.wrapping_sub(self.last) as i8);
        *cross = self.delta;
        self.last = sample;
        self.samples += 1;
        if self.samples.is_multiple_of(32) {
            let id = (0..11).min_by_key(|&i| self.error[i]).unwrap();
            if id != 0 {
                let k = &mut self.weights[(id - 1) / 2];
                if id % 2 == 1 && *k >= -16 {
                    *k -= 1
                } else if id % 2 == 0 && *k < 16 {
                    *k += 1
                }
            }
            self.error.fill(0);
        }
        sample
    }
}

#[derive(Default)]
pub(super) struct Decoder {
    lengths: Vec<u8>,
    trees: Vec<Tree>,
    audio: bool,
    channels: [Channel; 4],
    channel: usize,
    cross: i32,
    recent: [usize; 4],
    last: usize,
    history: Vec<u8>,
}

impl Decoder {
    fn tables(&mut self, b: &mut Bits) -> Result<()> {
        self.audio = b.get(1)? != 0;
        let keep = b.get(1)? != 0;
        let channels = if self.audio { b.get(2)? + 1 } else { 0 };
        let size = if self.audio { 257 * channels } else { 374 };
        if self.channel >= channels {
            self.channel = 0
        }
        let mut codes = [0; 19];
        for k in &mut codes {
            *k = b.get(4)? as u8
        }
        let tree = Tree::build(&codes)?;
        let mut lens = Vec::with_capacity(size);
        while lens.len() < size {
            let code = tree.symbol(b)?;
            if code < 16 {
                let prev = if keep {
                    self.lengths.get(lens.len()).copied().unwrap_or(0)
                } else {
                    0
                };
                lens.push((prev + code as u8) & 15);
            } else {
                let (v, n) = match code {
                    16 => (
                        *lens
                            .last()
                            .ok_or_else(|| anyhow::anyhow!("missing length"))?,
                        3 + b.get(2)?,
                    ),
                    17 => (0, 3 + b.get(3)?),
                    _ => (0, 11 + b.get(7)?),
                };
                ensure!(lens.len() + n <= size, "RAR2 table overflow");
                lens.resize(lens.len() + n, v);
            }
        }
        self.trees = if self.audio {
            lens.as_chunks::<257>()
                .0
                .iter()
                .map(|table| Tree::build(table))
                .collect::<Result<_>>()?
        } else {
            vec![
                Tree::build(&lens[..298])?,
                Tree::build(&lens[298..346])?,
                Tree::build(&lens[346..])?,
            ]
        };
        self.lengths = lens;
        Ok(())
    }

    fn reference(&self, sym: usize, b: &mut Bits) -> Result<(usize, usize)> {
        if sym == 256 {
            return Ok((self.recent[0], self.last));
        }
        if (261..269).contains(&sym) {
            let i = sym - 261;
            return Ok((
                1 + [0, 4, 8, 16, 32, 64, 128, 192][i] + b.get([2, 2, 3, 4, 5, 6, 6, 6][i])?,
                2,
            ));
        }
        let (dist, n) = if sym <= 260 {
            let d = self.recent[sym - 257];
            let slot = self.trees[2].symbol(b)?;
            (d, 2 + extra(b, slot)? + usize::from(d >= 257))
        } else {
            let len = 3 + extra(b, sym - 270)?;
            let slot = self.trees[1].symbol(b)?;
            let bits = (slot / 2).saturating_sub(1).min(16);
            let base = match slot {
                0..=3 => slot,
                4..=35 => (2 + (slot & 1)) << bits,
                _ => (slot - 32) << 16,
            };
            (base + 1 + b.get(bits)?, len)
        };
        Ok((
            dist,
            n + usize::from(dist >= 8192) + usize::from(dist >= 262144),
        ))
    }

    /// Ограничивает длину результата размером записи. CRC проверяет общий читатель.
    pub(super) fn decode(
        &mut self,
        src: &[u8],
        size: usize,
        window: usize,
        solid: bool,
    ) -> Result<Vec<u8>> {
        if !solid {
            *self = Self::default()
        }
        if size == 0 {
            return Ok(Vec::new());
        }
        let mut b = Bits::new(src, 8)?;
        if self.trees.is_empty() {
            self.tables(&mut b)?
        }
        let start = self.history.len();
        let end = start + size;
        while self.history.len() < end {
            if self.history.len().is_multiple_of(65536) {
                crate::control::checkpoint()?
            }
            let sym = self.trees[self.channel].symbol(&mut b)?;
            if sym == if self.audio { 256 } else { 269 } {
                self.tables(&mut b)?;
            } else if self.audio {
                self.history
                    .push(self.channels[self.channel].reconstruct(sym, &mut self.cross));
                self.channel = (self.channel + 1) % self.trees.len();
            } else if sym < 256 {
                self.history.push(sym as u8);
            } else {
                let (distance, n) = self.reference(sym, &mut b)?;
                ensure!(
                    distance > 0 && distance <= window && n > 0,
                    "invalid RAR2 distance"
                );
                self.recent.rotate_right(1);
                self.recent[0] = distance;
                self.last = n;
                // До начала первой записи словарь RAR2 заполнен нулями.
                // Конечная ссылка может захватить начало следующей записи Solid.
                // Хвост остаётся в истории, наружу возвращается только заявленная длина.
                for _ in 0..n {
                    let v = self
                        .history
                        .len()
                        .checked_sub(distance)
                        .map_or(0, |i| self.history[i]);
                    self.history.push(v);
                }
            }
        }
        // В конце записи может находиться переключатель таблиц следующего файла.
        if b.remaining() >= 40
            && self.trees[self.channel].symbol(&mut b)? == if self.audio { 256 } else { 269 }
        {
            self.tables(&mut b)?;
        }
        let bytes = self.history[start..end].to_vec();
        if self.history.len() > window {
            self.history.drain(..self.history.len() - window);
        }
        Ok(bytes)
    }
}
