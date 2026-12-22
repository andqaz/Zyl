//! Поиск повторов относительно первого кадра каждой восьмёрки без цепочек зависимостей.
use crate::blocks::encode;
use anyhow::Result;
use byteorder::{ByteOrder, LittleEndian as Le};
use std::sync::OnceLock;
const SAMPLE: usize = 24;
const MIN: usize = 512;

/// Ищет близкую версию кадра на той же границе. Пробы отсеивают чужие
/// кадры, а ссылки выдаются только после полного сравнения каждого участка.
/// Возвращает остаток и команды существующего формата без цепочек ссылок.
pub(crate) fn aligned(history: &[u8], input: &[u8], offset: usize) -> Option<(Vec<u8>, Vec<u8>)> {
    let base = history.get(offset..)?;
    if input.len() < 64 << 10 || input.len() > base.len() {
        return None;
    }
    // Записи метаданных перед файлами сдвигают данные даже при равном
    // размере самих файлов. Ищем смещение в ограниченном окне.
    let center = input.len() / 2;
    let radius = (input.len() / 128).min(8192);
    let key = &input[center..center + 32];
    let (dst, src) = if base[center..center + 32] == *key {
        (0, 0)
    } else {
        let pos = memchr::memmem::find(&base[center - radius..center + radius + 32], key)?;
        (radius.saturating_sub(pos), pos.saturating_sub(radius))
    };
    // В Solid64 начало совпадения может лежать в конце предыдущего кадра.
    // Не теряем префикс из-за искусственной границы в 1 МиБ.
    let src = (offset + src).saturating_sub(dst);
    let dst = dst.saturating_sub(offset);
    let end = input.len().min(dst + history.len() - src);
    let stride = (end - dst) / 16;
    let base = &history[src..];
    let mut misses = 0;
    for i in (0..16).map(|n| n * stride + stride / 2) {
        if input[dst + i..dst + i + 32] != base[i..i + 32] {
            misses += 1;
            if misses > 2 {
                return None;
            }
        }
    }
    let mut plain = Vec::new();
    let mut refs = Vec::new();
    let mut pos = dst;
    let mut used = 0;
    while pos + MIN <= end {
        let start = pos;
        while pos + 64 <= end && input[pos..pos + 64] == base[pos - dst..pos - dst + 64] {
            pos += 64;
        }
        while pos < end && base[pos - dst] == input[pos] {
            pos += 1;
        }
        if pos - start >= MIN {
            plain.extend_from_slice(&input[used..start]);
            for value in [start, src + start - dst, pos - start] {
                refs.extend_from_slice(&(value as u32).to_le_bytes());
            }
            used = pos;
        }
        if pos - used + plain.len() > input.len() / 64 {
            return None;
        }
        pos += 1;
    }
    plain.extend_from_slice(&input[used..]);
    (plain.len() + refs.len() <= input.len() / 64).then_some((plain, refs))
}
pub(crate) struct Anchor {
    data: Vec<u8>,
    index: OnceLock<AnchorIndex>,
    solid: bool,
}
struct AnchorIndex {
    slots: Vec<u32>,
    alternate: Vec<u32>,
}
// В начале блока всегда проверяем нулевую позицию. После ссылки
// продолжаем с первого подходящего ключа, не хешируя покрытые байты.
fn probes(input: &[u8], solid: bool, start: usize) -> impl Iterator<Item = (usize, usize)> + '_ {
    let end = input.len().saturating_sub(SAMPLE);
    let scan_end = if solid { end } else { start };
    let positions = (start..scan_end).filter(move |&i| {
        matches!(input[i], 0x8b | 0x65)
            || (Le::read_u32(&input[i..]).wrapping_mul(0x9e3779b9) >> 26 == 0
                && input[i..i + 4] != [0; 4])
    });
    // Только один из двух итераторов непустой. Обходимся без Box
    // и виртуального вызова на каждой позиции входного блока.
    let markers = if solid || start >= end {
        &[][..]
    } else {
        &input[start..end]
    };
    let sparse = memchr::memchr3_iter(0x8b, 0xe8, b'\n', markers).map(move |i| start + i);
    (start == 0 && input.len() >= SAMPLE)
        .then_some(0)
        .into_iter()
        .chain(positions)
        .chain(sparse)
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
impl AnchorIndex {
    // Возвращает позицию образца в опорном блоке и длины совпадения
    // слева и справа. Слева нельзя пересекать предыдущую ссылку.
    fn longest(
        &self,
        base: &[u8],
        input: &[u8],
        i: usize,
        h: usize,
        used: usize,
    ) -> (usize, usize, usize) {
        let mut best = (0, 0, 0);
        let mut longest = 0;
        for &slot in std::iter::once(&self.slots[h]).chain(self.alternate.get(h)) {
            if slot == u32::MAX {
                continue;
            }
            let p = slot as usize;
            if base[p..p + SAMPLE] != input[i..i + SAMPLE] {
                continue;
            }
            let mut left = 0;
            let mut right = SAMPLE;
            while left < i - used && left < p && input[i - left - 1] == base[p - left - 1] {
                left += 1
            }
            let limit = (input.len() - i).min(base.len() - p);
            while right + 64 <= limit
                && input[i + right..i + right + 64] == base[p + right..p + right + 64]
            {
                right += 64
            }
            while right < limit && input[i + right] == base[p + right] {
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

        best
    }
}

impl Anchor {
    pub(crate) fn bytes(&self) -> &[u8] {
        &self.data
    }
    pub(crate) fn new(data: &[u8], solid: bool) -> Self {
        Self {
            data: data.to_owned(),
            index: OnceLock::new(),
            solid,
        }
    }
    // Индексацию выполняет первый потребитель. Писатель может сразу
    // запустить сжатие опорного блока и продолжить обход файлов.
    fn build_index(&self) -> AnchorIndex {
        let solid = self.solid;
        let mut slots = vec![u32::MAX; 65536];
        let mut alternate = if solid {
            vec![u32::MAX; slots.len()]
        } else {
            Vec::new()
        };
        for (i, h) in probes(&self.data, solid, 0) {
            if slots[h] == u32::MAX {
                slots[h] = i as u32
            } else if solid {
                // Сохраняем и первое, и последнее вхождение. Общий префикс
                // двух файлов не означает, что за ним одинаковое продолжение.
                alternate[h] = i as u32;
            }
        }
        AnchorIndex { slots, alternate }
    }
    // Нулевой образец всегда первый в индексе. Точную копию или последний
    // неполный блок распознаём до построения индекса. Сначала сверяем хвост,
    // чтобы быстро пропускать файлы с общим длинным заголовком.
    fn exact_prefix(&self, input: &[u8]) -> bool {
        self.data.get(..input.len()).is_some_and(|prefix| {
            let tail = input.len().saturating_sub(SAMPLE);
            input[tail..] == prefix[tail..] && input[..tail] == prefix[..tail]
        })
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
        let exact = self.exact_prefix(&input);
        if !exact && let Some((tail, spans)) = aligned(&self.data, &input, 0) {
            plain = tail;
            refs = spans;
            used = input.len();
        } else if input.len() >= MIN && self.data.len() >= MIN {
            let mut candidates = probes(&input, self.solid, 0);
            while input.len() - used >= MIN {
                let Some((i, h)) = candidates.next() else {
                    break;
                };
                let (p, left, right) = if i == 0 && exact {
                    (0, 0, input.len())
                } else {
                    let index = self.index.get_or_init(|| self.build_index());
                    index.longest(&self.data, &input, i, h, used)
                };
                if left + right < MIN {
                    continue;
                }
                plain.extend(&input[used..i - left]);
                for value in [i - left, p - left, left + right] {
                    refs.extend((value as u32).to_le_bytes())
                }
                used = i + right;
                candidates = probes(&input, self.solid, used);
            }
        }
        if refs.is_empty() {
            #[cfg(feature = "alternate-codecs")]
            if level == 5
                && rayon::current_num_threads() > 1
                && let Some(frame) = zyl_codecs::zst::compress_text_tail(&input)
            {
                let frame = frame?;
                return Ok(if frame.len() < input.len() {
                    (1, frame)
                } else {
                    (0, input)
                });
            }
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
    fn shifted_versions_without_sparse_markers() {
        let mut x = 59u32;
        let data: Vec<u8> = (0..1 << 17)
            .map(|_| {
                x = x.wrapping_mul(1664525).wrapping_add(1013904223);
                32 + (x >> 26) as u8
            })
            .collect();
        for (a, b) in [(0, 117), (207, 0)] {
            let base = &data[a..a + 100000];
            let mut input = data[b..b + 100000].to_vec();
            input[2012] ^= 1;
            let anchor = Anchor::new(base, false);
            let (tag, packed) = anchor.compress(input.clone(), 5, false).unwrap();
            assert_eq!(tag, 4);
            assert!(packed.len() < 1024);
            assert!(crate::blocks::decode(tag, &packed, input.len(), base).unwrap() == input);
        }
    }

    #[test]
    fn resumed_probes_preserve_offsets_and_keys() {
        let bytes: Vec<_> = (0..4096).map(|i| (i * 137) as u8).collect();
        for solid in [false, true] {
            let all: Vec<_> = probes(&bytes, solid, 0).collect();
            for start in [1, 512, 1025, 4096 - SAMPLE, 4095, 4096] {
                assert!(
                    probes(&bytes, solid, start)
                        .eq(all.iter().copied().filter(|&(i, _)| i >= start))
                );
            }
            assert_eq!(probes(&[], solid, 0).count(), 0);
        }
    }

    #[test]
    fn exact_prefix_bypasses_index_but_checks_every_byte() {
        let base: Vec<_> = (0..8192).map(|i| (i * 37) as u8).collect();
        for solid in [false, true] {
            let anchor = Anchor::new(&base, solid);
            for n in [MIN, 4095, base.len()] {
                let (tag, data) = anchor.compress(base[..n].to_vec(), 5, false).unwrap();
                assert_eq!(tag, 4);
                assert_eq!(
                    crate::blocks::decode(tag, &data, n, &base).unwrap(),
                    base[..n]
                );
                assert!(anchor.index.get().is_none());
            }
            let mut changed = base.clone();
            changed[2048] ^= 1;
            let (tag, data) = anchor.compress(changed.clone(), 5, false).unwrap();
            assert_eq!(
                crate::blocks::decode(tag, &data, changed.len(), &base).unwrap(),
                changed
            );
            assert!(anchor.index.get().is_some());
        }
    }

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
