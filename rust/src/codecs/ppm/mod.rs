//! Декодирование символов PPMd-H в блоках RAR4 и 7z. Индексы контекстов
//! отделены от позиций в истории. Таблицы вероятностей принадлежат записи.
//! Алгоритм Дмитрия Шкарина, параметры сверены с публичной реализацией
//! Ppmd7 Игоря Павлова (public domain).
mod encode;
pub use encode::encode;
mod model;
mod pool;
mod range;
mod seven;
use anyhow::{Context as _, Result, ensure};
pub use range::Range;
pub use seven::Reader;

#[derive(Clone, Copy, PartialEq)]
enum Next {
    Empty,
    Text(usize),
    Context(usize),
}
#[derive(Clone, Copy)]
struct Symbol {
    byte: u8,
    freq: u32,
    next: Next,
}
struct Context {
    address: u32,
    suffix: Option<usize>,
    stats: Vec<Symbol>,
    sum: u32,
}
#[derive(Clone, Copy)]
struct Escape {
    sum: u16,
    shift: u8,
    count: u8,
}
/// Адаптивное состояние PPMd-H с ограниченным бюджетом памяти.
pub struct Model {
    nodes: Vec<Context>,
    text: Vec<u8>,
    active: usize,
    fall: usize,
    previous: u8,
    success: usize,
    run: i32,
    initial: i32,
    escape: u32,
    binary: Vec<[u32; 64]>,
    see: Vec<[Escape; 16]>,
    pool: pool::Pool,
    order: usize,
    memory: usize,
    budget: usize,
    /// Управляющий байт RAR, сохраняемый при перезапуске модели.
    pub mark: u8,
}

impl Model {
    /// Инициализирует модель после проверки параметров контейнера.
    pub fn checked(order: usize, memory: usize) -> Result<Self> {
        ensure!(
            (2..=64).contains(&order) && (2048..=256 << 20).contains(&memory),
            "invalid PPMd parameters"
        );
        Ok(Self::new(order, memory))
    }
    fn new(order: usize, memory: usize) -> Self {
        const BIAS: [u32; 8] = [
            0x3cdd, 0x1f3f, 0x59bf, 0x48f3, 0x64a1, 0x5abc, 0x6632, 0x6051,
        ];
        let stats = (0..=255)
            .map(|byte| Symbol {
                byte,
                freq: 1,
                next: Next::Empty,
            })
            .collect();
        let initial = -(order.min(12) as i32) - 1;
        let binary = (2..130)
            .map(|n| std::array::from_fn(|i| 16384 - BIAS[i % 8] / n))
            .collect();
        let see = (0..25)
            .map(|i| {
                [Escape {
                    sum: (i * 5 + 10) * 8,
                    shift: 3,
                    count: 4,
                }; 16]
            })
            .collect();
        let pool = pool::Pool::new(memory);
        Self {
            nodes: vec![Context {
                address: pool.initial(),
                suffix: None,
                stats,
                sum: 257,
            }],
            text: Vec::new(),
            active: 0,
            fall: order,
            previous: 0,
            success: 0,
            run: initial,
            initial,
            escape: 0,
            binary,
            see,
            pool,
            order,
            memory,
            budget: (memory * 8).min(128 << 20),
            mark: 2,
        }
    }
    fn estimate(&mut self, id: usize, masked: usize, high: usize) -> Result<Option<&mut Escape>> {
        let c = &self.nodes[id];
        let n = c.stats.len();
        if n == 256 {
            return Ok(None);
        }
        let mut diff = n.checked_sub(masked + 1).context("invalid PPM suffix")?;
        let mut row = diff.min(3);
        if diff >= 3 {
            diff -= 3;
            while diff >= row - 2 {
                diff -= row - 2;
                row += 1;
            }
        }
        let parent = self.nodes[c.suffix.context("missing PPM suffix")?]
            .stats
            .len();
        let index = high
            + usize::from(2 * n < parent + masked)
            + 2 * usize::from(c.sum < 11 * n as u32)
            + 4 * usize::from(2 * masked > n);
        Ok(Some(&mut self.see[row][index]))
    }
    /// Декодирует один символ, запрашивая байты по мере нормализации интервала.
    pub fn symbol(&mut self, b: &mut impl FnMut() -> Result<u8>, range: &mut Range) -> Result<u8> {
        self.process(&mut encode::Decode(range, b))
    }
    fn process(&mut self, range: &mut impl encode::Coding) -> Result<u8> {
        let mut hidden = [0u64; 4];
        let high = 8 * usize::from(self.previous >= 64);
        let mut id = self.active;
        let mut masked = 0;
        loop {
            let c = &self.nodes[id];
            let n = c.stats.len();
            if n == 1 {
                let s = c.stats[0];
                let suffix = self.nodes[c.suffix.context("PPM root")?].stats.len();
                let group = match suffix {
                    1 => 0,
                    2 => 2,
                    3..=11 => 4,
                    _ => 6,
                };
                let col = group
                    + high
                    + self.success
                    + 16 * usize::from(s.byte >= 64)
                    + ((self.run >> 26) & 32) as usize;
                ensure!((1..=128).contains(&s.freq));
                let p = &mut self.binary[s.freq as usize - 1][col];
                let threshold = *p;
                let hit = range.binary(s.byte, threshold)?;
                *p = *p - ((*p + 32) >> 7) + 128 * u32::from(hit);
                if hit {
                    range.interval(16384, 0, threshold)?;
                    self.success = 1;
                    self.run = self.run.wrapping_add(1);
                    self.nodes[id].stats[0].freq = (s.freq + 1).min(128);
                    return self.advance(id, 0);
                }
                range.miss(threshold)?;
                self.escape =
                    [25, 14, 9, 7, 5, 5, 4, 4, 4, 3, 3, 3, 2, 2, 2, 2][(*p >> 10) as usize];
            } else {
                let mut total = c.sum;
                if masked > 0 {
                    total = c
                        .stats
                        .iter()
                        .filter(|s| hidden[s.byte as usize / 64] & (1 << (s.byte % 64)) == 0)
                        .map(|s| s.freq)
                        .sum();
                    total += match self.estimate(id, masked, high)? {
                        None => 1,
                        Some(e) => {
                            let mean = e.sum >> e.shift;
                            e.sum -= mean;
                            mean.max(1) as u32
                        }
                    };
                }
                let count = range.count(total)?;
                let mut low = 0;
                for (index, s) in self.nodes[id].stats.iter().enumerate() {
                    if hidden[s.byte as usize / 64] & (1 << (s.byte % 64)) != 0 {
                        continue;
                    }
                    if range.selected(s.byte, count, low + s.freq) {
                        range.interval(total, low, s.freq)?;
                        if masked > 0 {
                            self.run = self.initial;
                            if let Some(e) = self.estimate(id, masked, high)?
                                && e.shift < 7
                            {
                                e.count -= 1;
                                if e.count == 0 {
                                    e.sum = e.sum.wrapping_mul(2);
                                    e.count = 3 << e.shift;
                                    e.shift += 1;
                                }
                            }
                        } else {
                            self.success = usize::from(index == 0 && 2 * s.freq > total);
                            self.run = self.run.wrapping_add(self.success as i32);
                        }
                        let old = self.nodes[id].stats.len();
                        let at = self.nodes[id].increment(index, masked == 0, self.fall != 0)?;
                        let node = &mut self.nodes[id];
                        self.pool.resize(
                            &mut node.address,
                            old,
                            node.stats.len(),
                            self.text.len(),
                        )?;
                        return self.advance(id, at);
                    }
                    low += s.freq;
                }
                range.interval(total, low, total - low)?;
                if masked > 0
                    && let Some(e) = self.estimate(id, masked, high)?
                {
                    e.sum = e.sum.wrapping_add(total as u16);
                }
            }
            self.success = 0;
            for s in &self.nodes[id].stats {
                hidden[s.byte as usize / 64] |= 1 << (s.byte % 64)
            }
            masked = n;
            loop {
                self.fall += 1;
                id = self.nodes[id].suffix.context("PPM escape past root")?;
                if self.nodes[id].stats.len() != masked {
                    break;
                }
            }
        }
    }
}
