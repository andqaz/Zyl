//! Поиск повторов относительно первого кадра каждой восьмёрки без цепочек зависимостей.
use crate::blocks::encode;
use anyhow::Result;
use byteorder::{ByteOrder, LittleEndian as Le};
const SAMPLE: usize = 24;
const MIN: usize = 512;
pub(crate) struct Anchor {
    data: Vec<u8>,
    slots: Vec<u32>,
    alternate: Vec<u32>,
    solid: bool,
}
fn probes(input: &[u8], solid: bool) -> impl Iterator<Item = (usize, usize)> + '_ {
    let end = input.len().saturating_sub(SAMPLE);
    // Сохраняем порядок смещений. Дополнительные ключи не зависят от
    // выравнивания начала записи, даже если длина имени изменилась.
    let positions: Box<dyn Iterator<Item = usize> + '_> = if solid {
        Box::new((0..end).filter(move |&i| {
            matches!(input[i], 0x8b | 0x65)
                || (Le::read_u32(&input[i..]).wrapping_mul(0x9e3779b9) >> 26 == 0
                    && input[i..i + 4] != [0; 4])
        }))
    } else {
        // Частые буквы в тексте дают миллионы одинаковых ключей.
        // Оставляем редкие разделители и команды ветвления.
        Box::new(memchr::memchr3_iter(0x8b, 0xe8, b'\n', &input[..end]))
    };
    std::iter::once(0)
        .chain(positions)
        .filter(move |&i| i + SAMPLE <= input.len())
        .map(move |i| {
            // Сдвиг сохраняет различия у периодических фрагментов вида A-B-A.
            let tail = Le::read_u64(&input[i + 16..]);
            let key = if solid {
                Le::read_u64(&input[i..])
                    ^ tail.rotate_left(19)
                    ^ Le::read_u64(&input[i + 8..]).rotate_left(37)
            } else {
                Le::read_u64(&input[i..]) ^ tail
            };
            (i, (key.wrapping_mul(0x9e3779b97f4a7c15) >> 48) as usize)
        })
}
impl Anchor {
    pub(crate) fn bytes(&self) -> &[u8] {
        &self.data
    }
    pub(crate) fn new(data: &[u8], solid: bool) -> Self {
        let mut slots = vec![u32::MAX; 65536];
        let mut alternate = if solid {
            vec![u32::MAX; slots.len()]
        } else {
            Vec::new()
        };
        for (i, h) in probes(data, solid) {
            if slots[h] == u32::MAX {
                slots[h] = i as u32
            } else if solid {
                // Сохраняем и первое, и последнее вхождение. Общий префикс
                // двух файлов не означает, что за ним одинаковое продолжение.
                alternate[h] = i as u32;
            }
        }
        Self {
            data: data.to_owned(),
            slots,
            alternate,
            solid,
        }
    }
    pub(crate) fn compress(
        &self,
        input: Vec<u8>,
        level: i32,
        compare_plain: bool,
    ) -> Result<(u8, Vec<u8>)> {
        let mut refs = vec![];
        let mut plain = vec![];
        let mut used = 0;
        for (i, h) in probes(&input, self.solid) {
            if i < used || input.len() - used < MIN {
                continue;
            }
            let mut best = (0, 0, 0);
            let mut longest = 0;
            for &slot in std::iter::once(&self.slots[h]).chain(self.alternate.get(h)) {
                if slot == u32::MAX {
                    continue;
                }
                let p = slot as usize;
                if self.data[p..p + SAMPLE] != input[i..i + SAMPLE] {
                    continue;
                }
                let mut left = 0;
                let mut right = SAMPLE;
                while left < i - used && left < p && input[i - left - 1] == self.data[p - left - 1]
                {
                    left += 1
                }
                let limit = (input.len() - i).min(self.data.len() - p);
                while right + 64 <= limit
                    && input[i + right..i + right + 64] == self.data[p + right..p + right + 64]
                {
                    right += 64
                }
                while right < limit && input[i + right] == self.data[p + right] {
                    right += 1
                }
                if left + right > longest {
                    best = (p, left, right);
                    longest = left + right;
                    if longest == input.len() - used {
                        break;
                    }
                }
            }
            if longest < MIN {
                continue;
            }
            let (p, left, right) = best;
            plain.extend(&input[used..i - left]);
            for value in [i - left, p - left, left + right] {
                refs.extend((value as u32).to_le_bytes())
            }
            used = i + right;
            if used == input.len() {
                break;
            }
        }
        if refs.is_empty() {
            return encode(input, level);
        }
        plain.extend(&input[used..]);
        let (codec, mut data) = encode(plain, level)?;
        let count = refs.len() / 12;
        data.extend(refs);
        data.push(codec);
        data.extend((count as u16).to_le_bytes());
        if self.solid || compare_plain {
            let normal = encode(input, level)?;
            return Ok(if normal.1.len() <= data.len() {
                normal
            } else {
                (4, data)
            });
        }
        if data.len() >= input.len() {
            return encode(input, level);
        }
        Ok((4, data))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn second_match_after_shared_prefix() {
        let mut base = vec![0x8b; SAMPLE];
        base.resize(1024, 1);
        let mut target = vec![0x8b; SAMPLE];
        target.extend((0..4096).map(|i| ((i * 137 + i * i) % 251) as u8));
        base.extend(&target);
        let anchor = Anchor::new(&base, true);
        let (tag, data) = anchor.compress(target.clone(), 5, false).unwrap();
        assert_eq!(tag, 4);
        assert_eq!(
            crate::blocks::decode(tag, &data, target.len(), &base).unwrap(),
            target
        );
    }
}
