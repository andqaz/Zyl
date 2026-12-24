//! Битовые потоки и канонические коды RAR. Таблицы проверяются до чтения
//! символов. Последний байт блока может содержать неполные данные.
use anyhow::{Context, Result, bail, ensure};
pub(super) struct Bits<'a> {
    bytes: &'a [u8],
    stream: Option<(&'a mut dyn std::io::Read, Vec<u8>)>,
    pos: usize,
    end: usize,
}
impl<'a> Bits<'a> {
    pub fn new(bytes: &'a [u8], tail: usize) -> Result<Self> {
        ensure!(
            !bytes.is_empty() && (1..=8).contains(&tail),
            "invalid RAR block"
        );
        Ok(Self {
            bytes,
            stream: None,
            pos: 0,
            end: (bytes.len() - 1) * 8 + tail,
        })
    }
    /// Сохраняет неполный байт между чтениями, не переходя границу записи.
    pub(super) fn stream(reader: &'a mut dyn std::io::Read, length: usize) -> Result<Self> {
        ensure!(length > 0 && length <= usize::MAX / 8);
        Ok(Self {
            bytes: &[],
            stream: Some((reader, Vec::new())),
            pos: 0,
            end: length * 8,
        })
    }
    fn refill(&mut self) -> Result<()> {
        let Some((reader, buf)) = &mut self.stream else {
            return Ok(());
        };
        let used = self.pos / 8;
        ensure!(used <= buf.len(), "invalid RAR cursor");
        if buf.len() - used >= 8 || buf.len() == self.end.div_ceil(8) {
            return Ok(());
        }
        buf.drain(..used);
        self.pos -= used * 8;
        self.end -= used * 8;
        let keep = buf.len();
        buf.resize(self.end.div_ceil(8).min(65536), 0);
        reader.read_exact(&mut buf[keep..])?;
        Ok(())
    }
    fn buffer(&self) -> &[u8] {
        self.stream
            .as_ref()
            .map_or(self.bytes, |(_, buf)| buf.as_slice())
    }
    pub fn align(&mut self) {
        self.pos = self.pos.next_multiple_of(8)
    }
    pub(super) fn padding(&mut self) -> Result<bool> {
        self.refill()?;
        if self.end > self.buffer().len() * 8 {
            return Ok(false);
        }
        let tail = self.remaining();
        let partial = tail % 8;
        Ok((partial == 0 || self.peek(partial) == 0)
            && self.buffer()[(self.pos + partial) / 8..]
                .iter()
                .all(|&b| b == 0))
    }
    pub(super) fn remaining(&self) -> usize {
        self.end.saturating_sub(self.pos)
    }
    pub fn more(&self) -> bool {
        self.pos < self.end
    }
    /// Отдаёт байты без копии только на точной границе кодов.
    pub(super) fn aligned_tail(&mut self) -> Option<&'a [u8]> {
        if self.stream.is_some() || !(self.pos | self.end).is_multiple_of(8) {
            return None;
        }
        let bytes = self.bytes.get(self.pos / 8..self.end / 8)?;
        self.pos = self.end;
        Some(bytes)
    }
    pub(super) fn peek(&self, n: usize) -> usize {
        let mut b = [0u8; 8];
        let at = self.pos / 8;
        if let Some(word) = self.buffer()[at..].first_chunk() {
            return ((u64::from_be_bytes(*word) << (self.pos & 7)) >> (64 - n)) as usize;
        }
        let len = self.buffer().len() - at;
        b[..len].copy_from_slice(&self.buffer()[at..at + len]);
        ((u64::from_be_bytes(b) << (self.pos & 7)) >> (64 - n)) as usize
    }
    #[inline]
    pub fn get(&mut self, n: usize) -> Result<usize> {
        if n == 0 {
            return Ok(0);
        }
        ensure!(n <= 48 && self.pos + n <= self.end, "short RAR bits");
        self.refill()?;
        let v = self.peek(n);
        self.pos += n;
        Ok(v)
    }
}
#[derive(Default)]
pub(super) struct Tree {
    bits: usize,
    items: Vec<(u16, u8)>,
}
impl Tree {
    pub(super) fn build(lengths: &[u8]) -> Result<Self> {
        let bits = *lengths.iter().max().unwrap_or(&0) as usize;
        ensure!(bits <= 15);
        let mut items = Vec::with_capacity(1 << bits);
        for n in 1..=bits {
            for (sym, &len) in lengths.iter().enumerate() {
                if len as usize != n {
                    continue;
                }
                let end = items.len() + (1 << (bits - n));
                ensure!(end <= 1 << bits, "oversubscribed RAR table");
                items.resize(end, (sym as u16, len));
            }
        }
        Ok(Self { bits, items })
    }
    /// Если все коды совпадают с байтами, команды LZ в блоке невозможны.
    pub(super) fn identity(&self) -> bool {
        self.bits == 8
            && self.items.len() == 256
            && self
                .items
                .iter()
                .enumerate()
                .all(|(i, &v)| v == (i as u16, 8))
    }
    /// Читает до трёх кодов RAR5 из одного слова. Возвращает команду LZ
    /// либо None, если все три кода оказались обычными байтами.
    #[inline]
    pub(super) fn literals(&self, b: &mut Bits, dst: &mut Vec<u8>) -> Result<Option<usize>> {
        // Три кода по 15 бит и сдвиг до 7 бит помещаются даже при неполном
        // последнем байте. Хвост проверяет обычный декодер.
        let Some(word) = b.buffer()[b.pos / 8..].first_chunk::<8>() else {
            return self.symbol(b).map(Some);
        };
        ensure!(self.bits > 0, "missing RAR table");
        let mut value = u64::from_be_bytes(*word) << (b.pos & 7);
        for _ in 0..3 {
            let index = (value >> (64 - self.bits)) as usize;
            let &(sym, len) = self.items.get(index).context("invalid RAR code")?;
            b.pos += len as usize;
            if sym > 255 {
                return Ok(Some(sym as usize));
            }
            dst.push(sym as u8);
            value <<= len;
        }
        Ok(None)
    }
    #[inline]
    pub fn symbol(&self, b: &mut Bits) -> Result<usize> {
        ensure!(self.bits > 0, "missing RAR table");
        // Код занимает до 15 бит, смещение внутри байта — ещё до семи.
        // Четыре полных байта гарантируют, что код не заденет неполный хвост.
        if let Some(word) = b.buffer()[b.pos / 8..].first_chunk::<4>() {
            let prefix = (u32::from_be_bytes(*word) << (b.pos & 7)) >> (32 - self.bits);
            let &(value, length) = self
                .items
                .get(prefix as usize)
                .context("invalid RAR code")?;
            b.pos += length as usize;
            return Ok(value as usize);
        }
        b.refill()?;
        let Some(&(v, n)) = self.items.get(b.peek(self.bits)) else {
            bail!("invalid RAR code")
        };
        b.pos += n as usize;
        ensure!(b.pos <= b.end, "short RAR code");
        Ok(v as usize)
    }
}
#[derive(Default)]
pub(super) struct Tables {
    pub main: Tree,
    pub distance: Tree,
    pub low: Tree,
    pub repeat: Tree,
    lengths: Vec<u8>,
}
impl Tables {
    pub fn parse(&mut self, b: &mut Bits, five: bool, delta: bool) -> Result<()> {
        let mut prefix = [0; 20];
        let mut i = 0;
        while i < 20 {
            let v = b.get(4)?;
            if v == 15 {
                let zeros = b.get(4)?;
                if zeros > 0 {
                    i += zeros + 2;
                    continue;
                }
            }
            prefix[i] = v as u8;
            i += 1
        }
        let tree = Tree::build(&prefix)?;
        let (a, d, l, r) = if five {
            (306, 64, 16, 44)
        } else {
            (299, 60, 17, 28)
        };
        let count = a + d + l + r;
        let mut lens = Vec::with_capacity(count);
        while lens.len() < count {
            let v = tree.symbol(b)?;
            if v < 16 {
                let old = if delta {
                    self.lengths.get(lens.len()).copied().unwrap_or(0)
                } else {
                    0
                };
                lens.push((old + v as u8) & 15);
            } else {
                let n = if v & 1 == 0 {
                    3 + b.get(3)?
                } else {
                    11 + b.get(7)?
                };
                let value = if v >= 18 {
                    0
                } else {
                    *lens
                        .last()
                        .ok_or_else(|| anyhow::anyhow!("invalid RAR repeat"))?
                };
                ensure!(n <= count - lens.len(), "RAR length overflow");
                lens.resize(lens.len() + n, value)
            }
        }
        self.main = Tree::build(&lens[..a])?;
        self.distance = Tree::build(&lens[a..a + d])?;
        self.low = Tree::build(&lens[a + d..a + d + l])?;
        self.repeat = Tree::build(&lens[a + d + l..])?;
        self.lengths = lens;
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::{Bits, Tree};

    #[test]
    fn grouped_literals_stop_at_command_and_match_scalar_tail() {
        let mut lengths = [0; 257];
        lengths[65] = 1;
        lengths[256] = 1;
        let tree = Tree::build(&lengths).unwrap();
        for skip in 0..8 {
            let src = (0x2100_0000_0000_0000u64 >> skip).to_be_bytes();
            let mut bits = Bits::new(&src, 1).unwrap();
            bits.get(skip).unwrap();
            let mut dst = vec![];
            assert_eq!(tree.literals(&mut bits, &mut dst).unwrap(), Some(256));
            assert_eq!(dst, b"AA");
            assert_eq!(bits.pos, skip + 3);
        }
        let mut tail = Bits::new(&[0], 1).unwrap();
        assert_eq!(tree.literals(&mut tail, &mut vec![]).unwrap(), Some(65));
        assert!(tree.literals(&mut tail, &mut vec![]).is_err());
    }

    #[test]
    fn streaming_codes_across_refill_and_tail() {
        let bytes: Vec<u8> = (0..65543).map(|i| i as u8).collect();
        let tree = Tree::build(&[8; 256]).unwrap();
        let mut reader = bytes.as_slice();
        let mut stream = Bits::stream(&mut reader, bytes.len()).unwrap();
        for &byte in &bytes {
            assert_eq!(tree.symbol(&mut stream).unwrap(), usize::from(byte));
        }
        assert!(tree.symbol(&mut stream).is_err());
    }

    #[test]
    fn long_codes_at_unaligned_offsets() {
        let tree = Tree::build(&[15, 15]).unwrap();
        for skip in 0..8 {
            let bytes = (1u32 << (17 - skip)).to_be_bytes();
            let mut bits = Bits::new(&bytes, 1).unwrap();
            bits.get(skip).unwrap();
            assert_eq!(tree.symbol(&mut bits).unwrap(), 1);
            assert!(tree.symbol(&mut bits).is_err());
        }
        let mut missing = Bits::new(&[255; 4], 8).unwrap();
        assert!(tree.symbol(&mut missing).is_err());
    }
}
