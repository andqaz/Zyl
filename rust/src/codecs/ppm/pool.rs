//! Логическая адресация PPMd-H для RAR4. Модель меняет вероятности при
//! исчерпании словаря. Для воспроизведения этой границы считаем 12-байтовые
//! ячейки формата независимо от фактического размещения структур Rust.
use anyhow::Result;
const UNIT: usize = 12;

#[derive(Debug)]
pub(super) struct Restart;
impl std::fmt::Display for Restart {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.write_str("PPMd dictionary full")
    }
}
impl std::error::Error for Restart {}

/// Смещения хранятся в ячейках относительно начала модели, текст растёт снизу.
pub(super) struct Pool {
    low: usize,
    high: usize,
    floor: usize,
    fragment: usize,
    bins: [Vec<u32>; 129],
    until_merge: u8,
}

fn width(n: usize) -> usize {
    match n {
        0..=1 => 0,
        _ => {
            let units = n.div_ceil(2);
            let step = match units {
                1..=4 => 1,
                5..=12 => 2,
                13..=24 => 3,
                _ => 4,
            };
            units.next_multiple_of(step)
        }
    }
}

impl Pool {
    pub(super) fn new(size: usize) -> Self {
        let high = size / UNIT;
        let floor = high - size / (8 * UNIT) * 7;
        Self {
            low: floor + 128,
            high: high - 1,
            floor,
            fragment: size % UNIT,
            bins: std::array::from_fn(|_| Vec::new()),
            until_merge: 0,
        }
    }
    pub(super) fn text_limit(&self) -> usize {
        self.floor * UNIT + self.fragment
    }
    pub(super) fn initial(&self) -> u32 {
        self.floor as u32
    }
    fn release(&mut self, mut start: u32, mut units: usize) {
        while units > 0 {
            let mut count = units.min(128);
            while count > 1 && width(2 * count) != count {
                count -= 1
            }
            self.bins[count].push(start);
            units -= count;
            start += count as u32;
        }
    }
    fn coalesce(&mut self) {
        // Порядок возврата свободных участков определяет момент перезапуска
        // модели. Сортировка по адресу расходится с PPMd7 при фрагментации.
        let mut order = Vec::new();
        let mut lengths = std::collections::HashMap::new();
        for (count, bin) in self.bins.iter_mut().enumerate().rev() {
            for at in bin.drain(..) {
                order.push(at);
                lengths.insert(at, count);
            }
        }
        for &at in &order {
            let Some(mut n) = lengths.get(&at).copied() else {
                continue;
            };
            while let Some(&k) = lengths.get(&(at + n as u32)) {
                if n + k >= 65536 {
                    break;
                }
                lengths.remove(&(at + n as u32));
                n += k;
            }
            lengths.insert(at, n);
        }
        for at in order {
            if let Some(n) = lengths.remove(&at) {
                self.release(at, n)
            }
        }
        self.until_merge = 255;
    }
    fn reserve(&mut self, count: usize, text: usize) -> Result<u32> {
        if let Some(pos) = self.bins[count].pop() {
            return Ok(pos);
        }
        if self.low + count <= self.high {
            let addr = self.low;
            self.low += count;
            return Ok(addr as u32);
        }
        if self.until_merge == 0 {
            self.coalesce()
        }
        for n in count..=128 {
            if let Some(pos) = self.bins[n].pop() {
                self.release(pos + count as u32, n - count);
                return Ok(pos);
            }
        }
        self.until_merge -= 1;
        if self.text_limit() <= text + count * UNIT {
            return Err(Restart.into());
        }
        self.floor -= count;
        Ok(self.floor as u32)
    }
    pub(super) fn context(&mut self, text: usize) -> Result<()> {
        if self.high > self.low {
            self.high -= 1
        } else {
            self.reserve(1, text)?;
        }
        Ok(())
    }
    pub(super) fn resize(
        &mut self,
        address: &mut u32,
        old: usize,
        new: usize,
        text: usize,
    ) -> Result<()> {
        let (before, after) = (width(old), width(new));
        if before == after {
            return Ok(());
        }
        if after > before {
            let pos = self.reserve(after, text)?;
            self.release(*address, before);
            *address = pos;
        } else if let Some(pos) = self.bins[after].pop() {
            self.release(*address, before);
            *address = pos;
        } else {
            self.release(*address + after as u32, before - after);
        }
        Ok(())
    }
}
