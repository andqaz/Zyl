//! Общий словарь Solid64. Поиск выполняется в порядке входных кадров,
//! а рабочие потоки независимо сжимают остатки и собирают команды копирования.
use crate::blocks::{BLOCK, GROUP};
use anyhow::Result;

const BITS: u32 = 21;
const EMPTY: u32 = u32::MAX;
const MIN: usize = 64;

#[derive(Default)]
pub(super) struct Window {
    history: Vec<u8>,
    slots: Vec<[u32; 2]>,
}

pub(super) struct Plan {
    literals: Vec<u8>,
    spans: Vec<u8>,
}

impl Window {
    pub(super) fn reset(&mut self) {
        self.history.clear();
        self.slots.fill([EMPTY; 2]);
    }

    pub(super) fn bytes(&self) -> &[u8] {
        &self.history
    }

    /// Ищет повторы только в завершённых кадрах. Выбор ключа зависит от
    /// содержимого, поэтому вставка байта не сбивает поиск во всём файле.
    pub(super) fn scan(&mut self, block: &[u8]) -> Option<Plan> {
        if self.slots.is_empty() {
            self.slots.resize(1 << BITS, [EMPTY; 2]);
            self.history.reserve(GROUP * BLOCK);
        }
        let start = self.history.len();
        // Проверяем все опорные кадры группы, включая вытесненные из таблицы.
        // Копии не должны засорять индекс более ранних уникальных участков.
        for i in (0..start / BLOCK).rev() {
            if let Some((literals, spans)) = crate::dedup::aligned(&self.history, block, i * BLOCK)
                && literals.len() <= 128
            {
                self.history.extend_from_slice(block);
                return Some(Plan { literals, spans });
            }
        }
        let mut literals = Vec::new();
        let mut spans = Vec::new();
        let mut used = 0;
        for (i, bytes) in block.windows(8).enumerate() {
            let word = u64::from_le_bytes(bytes.try_into().unwrap());
            let key = word.wrapping_mul(0x9e3779b97f4a7c15);
            if (key >> 28) & 31 != 0 || word == 0 {
                continue;
            }
            let slots = &mut self.slots[(key >> (64 - BITS)) as usize];
            let old = *slots;
            let pos = (start + i) as u32;
            if old[0] == EMPTY || old[0] as usize + 64 <= start + i {
                *slots = [pos, old[0]];
            }
            if i < used || block.len() - used < MIN {
                continue;
            }
            let mut best = (0, 0, 0);
            for p in old.map(|p| p as usize) {
                if p >= start || self.history[p..p + 8] != *bytes {
                    continue;
                }
                let mut left = 0;
                while left < p.min(i - used) && block[i - left - 1] == self.history[p - left - 1] {
                    left += 1;
                }
                let mut right = 8;
                let max = (start - p).min(block.len() - i);
                while right + 32 <= max
                    && block[i + right..i + right + 32] == self.history[p + right..p + right + 32]
                {
                    right += 32;
                }
                while right < max && block[i + right] == self.history[p + right] {
                    right += 1;
                }
                if left + right > best.2 {
                    best = (i - left, p - left, left + right);
                }
            }
            let (at, from, len) = best;
            if len >= MIN {
                literals.extend_from_slice(&block[used..at]);
                for n in [at, from, len] {
                    spans.extend_from_slice(&(n as u32).to_le_bytes());
                }
                used = at + len;
            }
        }
        self.history.extend_from_slice(block);
        if spans.is_empty() || used - literals.len() < spans.len() * 3 + 512 {
            return None;
        }
        literals.extend_from_slice(&block[used..]);
        Some(Plan { literals, spans })
    }
}

impl Plan {
    pub(super) fn useful(&self, size: usize) -> bool {
        self.literals.len() + self.spans.len() + size / 32 < size
    }
    /// Остаток не может содержать вложенных ссылок на словарь.
    pub(super) fn encode(self, level: i32) -> Result<Vec<u8>> {
        let (codec, mut data) = crate::blocks::encode(self.literals, level)?;
        data.extend_from_slice(&self.spans);
        data.push(codec);
        data.extend_from_slice(&((self.spans.len() / 12) as u16).to_le_bytes());
        Ok(data)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::blocks::decode;

    #[test]
    fn aligned_copy_spans_two_previous_frames() -> Result<()> {
        let mut x = 391u32;
        let mut dict = Window::default();
        let history: Vec<_> = (0..2 * BLOCK)
            .map(|_| {
                x = x.wrapping_mul(1664525).wrapping_add(1013904223);
                (x >> 24) as u8
            })
            .collect();
        for frame in history.chunks_exact(BLOCK) {
            dict.scan(frame);
        }
        let mut input = history[BLOCK - 300..2 * BLOCK - 300].to_vec();
        input[5700] ^= 1;
        let packet = dict.scan(&input).unwrap().encode(5)?;
        assert!(packet.len() < 128);
        assert!(decode(6, &packet, BLOCK, &history)? == input);
        Ok(())
    }

    #[test]
    fn shifted_repeats_and_reset() -> Result<()> {
        let mut dict = Window::default();
        let mut x = 12345u32;
        let data: Vec<_> = (0..65536)
            .map(|_| {
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                x as u8
            })
            .collect();
        assert!(dict.scan(&data).is_none());
        let mut shifted = b"new prefix".to_vec();
        shifted.extend_from_slice(&data);
        shifted.extend_from_slice(b"suffix");
        let packet = dict.scan(&shifted).unwrap().encode(5)?;
        assert!(packet.len() < 256);
        assert_eq!(decode(6, &packet, shifted.len(), &data)?, shifted);
        assert!(decode(6, &packet, shifted.len(), &data[..128]).is_err());
        assert!(decode(4, &packet, shifted.len(), &[]).is_err());
        dict.reset();
        assert!(dict.scan(&shifted).is_none());
        Ok(())
    }

    #[test]
    fn rejects_nested_or_overlapping_copies() {
        let base = [0; 128];
        let mut spans = vec![0; 27];
        spans[8] = 64;
        spans[20] = 64;
        spans[25] = 2;
        assert!(decode(6, &spans, 128, &base).is_err());
        spans[12] = 64;
        assert_eq!(decode(6, &spans, 128, &base).unwrap(), base);
        spans[24] = 6;
        assert!(decode(6, &spans, 128, &base).is_err());
    }
}
