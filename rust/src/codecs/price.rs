//! Стоимость коротких последовательностей LZMA в шестнадцатых долях бита.
//! Оценки берутся из текущих вероятностей без изменения состояния кодера.
//! Длинные однозначные совпадения проходят без обхода деревьев цен.
use super::Model;

const BIT: u32 = 16;
const fn prices() -> [u8; 2049] {
    let mut table = [0; 2049];
    let mut p = 1usize;
    while p <= 2048 {
        let top = p.ilog2();
        // Линейная интерполяция -log2(p/2048) между степенями двойки.
        table[p] = ((12 - top) * BIT - ((p as u32 * BIT) >> top)) as u8;
        p += 1;
    }
    table[0] = table[1];
    table
}
const PRICES: [u8; 2049] = prices();
#[inline]
fn bit(p: u16, one: bool) -> u32 {
    PRICES[if one { 2048 - p } else { p } as usize] as u32
}
#[inline]
fn path(probs: &[u16], value: usize, width: usize) -> u32 {
    let mut price = 0;
    let mut index = 1;
    for shift in (0..width).rev() {
        let next = (value >> shift) & 1;
        price += bit(probs[index], next != 0);
        index = index * 2 + next;
    }
    price
}
impl Model {
    fn literal_price(&self, data: &[u8], pos: usize, state: usize) -> u32 {
        let prev = if pos == 0 { 0 } else { data[pos - 1] as usize };
        let context = ((pos & self.lp) << self.lc) + (prev >> (8 - self.lc));
        let p = &self.literals[context];
        let price = bit(self.matches[state][pos & self.pb], false);
        let value = data[pos] as usize;
        if state < 7 {
            return price + path(p, value, 8);
        }
        let reference = data[pos - self.reps[0]] as usize;
        let mut index = 1;
        let mut sum = price;
        let mut same = true;
        for shift in (0..8).rev() {
            let guess = (reference >> shift) & 1;
            let actual = (value >> shift) & 1;
            let offset = if same { (guess + 1) << 8 } else { 0 };
            sum += bit(p[index + offset], actual != 0);
            index = index * 2 + actual;
            same &= actual == guess;
        }
        sum
    }
    fn short_price(&self, pos: usize, n: usize, d: usize) -> u32 {
        let ps = pos & self.pb;
        let rep = &self.rep[self.state];
        let mut cost = bit(self.matches[self.state][ps], true);
        let length = if let Some(id) = self.reps.iter().position(|&v| v == d) {
            cost += bit(rep[0], true) + bit(rep[1], id != 0);
            cost += match id {
                0 => bit(self.short[self.state][ps], true),
                1 => bit(rep[2], false),
                _ => bit(rep[2], true) + bit(rep[3], id == 3),
            };
            &self.repeat
        } else {
            let x = d - 1;
            let slot = if x < 4 {
                x
            } else {
                let high = x.ilog2() as usize;
                2 * high + ((x >> (high - 1)) & 1)
            };
            cost += bit(rep[0], false) + path(&self.slots[(n - 2).min(3)], slot, 6);
            // Младшие разряды расстояния почти равновероятны.
            cost += BIT * (slot / 2).saturating_sub(1) as u32;
            &self.normal
        };
        cost + bit(length.choice[0], false) + path(&length.low[ps], n - 2, 3)
    }
    /// Сопоставляет обычную ссылку, повтор и запись байтов по отдельности.
    pub(crate) fn choose(
        &self,
        data: &[u8],
        pos: usize,
        normal: (usize, usize),
        repeat: (usize, usize),
    ) -> (usize, usize) {
        let (n, d) = normal;
        if repeat.0 >= 2 && repeat.0 >= n {
            return repeat;
        }
        if n < 3 {
            return normal;
        }
        if n > 8 {
            return if repeat.0 + 1 == n && d > 32 {
                repeat
            } else {
                normal
            };
        }
        if n >= 5 && repeat.0 < 2 {
            return normal;
        }
        let mut best = normal;
        // Дальняя ссылка вытесняет полезное расстояние из четырёх
        // последних ссылок. На короткой серии учитываем и эту потерю.
        let eviction = if (n == 3 && d >= 4096) || (n == 4 && d >= 262144) {
            15 * BIT
        } else {
            0
        };
        let mut cost = self.short_price(pos, n, d) + eviction;
        if repeat.0 >= 2 && repeat.0 + 2 >= n {
            // После повтора остаётся до двух байтов. Учитываем возможность
            // следующего совпадения, не изменяя вероятности до выбора.
            let alternative =
                self.short_price(pos, repeat.0, repeat.1) + (n - repeat.0) as u32 * 5 * BIT;
            if alternative < cost {
                cost = alternative;
                best = repeat
            }
        }
        if n <= 4 && d >= 128 && best == normal {
            let mut state = self.state;
            let mut literals = 0;
            for at in pos..pos + n {
                literals += self.literal_price(data, at, state);
                if literals >= cost {
                    return best;
                }
                state = if state >= 10 {
                    state - 6
                } else {
                    state.saturating_sub(3)
                };
            }
            return (0, 0);
        }
        best
    }
}
