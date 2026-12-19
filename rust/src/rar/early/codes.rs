//! Префиксные коды RAR 1.x. Число кодов каждой длины определяет
//! каноническую нумерацию. Последняя длина покрывает оставшееся пространство.
use super::super::huffman::Bits;
use anyhow::Result;

fn rank(b: &mut Bits, first: usize, counts: &[usize]) -> Result<usize> {
    let mut code = b.get(first)?;
    let mut base = 0;
    for &count in counts {
        if code < count {
            break;
        }
        base += count;
        code = 2 * (code - count) + b.get(1)?;
    }
    Ok(base + code)
}

pub(super) fn symbol(b: &mut Bits, model: usize) -> Result<usize> {
    match model {
        0 => rank(b, 4, &[8, 8, 8, 9, 0, 0, 0, 0]),
        1 => rank(b, 5, &[4, 40, 16, 16, 4, 0, 47]),
        2 => rank(b, 5, &[2, 5, 46, 64, 116]),
        3 => rank(b, 6, &[2, 14, 202, 33]),
        _ => rank(b, 8, &[255]),
    }
}

pub(super) fn length(b: &mut Bits, long: bool) -> Result<usize> {
    if long {
        rank(b, 3, &[5, 2, 2, 4, 5, 4, 4, 8, 2])
    } else {
        rank(b, 2, &[2, 1, 2, 2, 4, 5, 4, 4, 8, 0])
    }
}

pub(super) fn short(b: &mut Bits, wide: bool, toggle: bool) -> Result<usize> {
    let prefix = b.peek(8);
    let (token, width) = match prefix {
        0..=63 => (0, if wide { 2 } else { 1 }),
        64..=95 if wide => (1, 3),
        96..=127 if wide => (2, 3),
        64..=127 => (0, 1),
        128..=143 => (10, 4),
        144..=151 => (11, 5),
        152..=155 => (12, 6),
        156..=159 => (13, 6),
        176..=191 if toggle => (14, 4),
        160..=191 => (if wide { 3 } else { 1 }, 3 + usize::from(toggle)),
        192..=207 => (9, 4),
        208..=223 => (if wide { 4 } else { 2 }, 4),
        224..=239 => (if wide { 5 } else { 3 }, 4),
        240..=247 => (if wide { 6 } else { 4 }, 5),
        248..=251 if wide => (7, 6),
        252..=255 if wide => (8, 6),
        248..=251 => (5, 6),
        252..=253 => (6, 7),
        _ => (7 + (prefix & 1), 8),
    };
    b.get(width)?;
    Ok(token)
}

/// Динамический алфавит с группировкой символов по частоте.
pub(super) struct Order {
    entries: [(u8, u8); 256],
    first: [u8; 256],
}
impl Order {
    pub(super) fn new(reverse: bool) -> Self {
        Self {
            entries: std::array::from_fn(|i| {
                (
                    if reverse {
                        (i as u8).wrapping_neg()
                    } else {
                        i as u8
                    },
                    0,
                )
            }),
            first: [0; 256],
        }
    }
    pub(super) fn normalize(&mut self) {
        self.first.fill(0);
        for (i, item) in self.entries.iter_mut().enumerate() {
            item.1 = 7 - (i / 32) as u8;
            if i % 32 == 0 {
                self.first[item.1 as usize] = i as u8;
            }
        }
    }
    pub(super) fn promote(&mut self, i: usize, limit: u8) -> u8 {
        if self.entries[i].1 >= limit {
            self.normalize()
        }
        let (value, freq) = &mut self.entries[i];
        let result = *value;
        let start = &mut self.first[*freq as usize];
        *freq += 1;
        self.entries.swap(i, *start as usize);
        *start = start.wrapping_add(1);
        result
    }
}
