//! Чтение компактных чисел 7z, таблиц блоков, подфайлов и свойств.
//! Все длины проверяются до выделения буферов или чтения вложенных данных.
use super::*;
use anyhow::{Context, bail};
use byteorder::{LittleEndian as Le, ReadBytesExt};

pub(super) struct Cursor<'a>(pub &'a [u8]);
impl<'a> Cursor<'a> {
    fn take(&mut self, n: usize) -> Result<&'a [u8]> {
        let (b, tail) = self.0.split_at_checked(n).context("truncated 7z header")?;
        self.0 = tail;
        Ok(b)
    }
    pub fn byte(&mut self) -> Result<u8> {
        Ok(self.0.read_u8()?)
    }
    fn number(&mut self) -> Result<u64> {
        let first = self.byte()?;
        let n = first.leading_ones() as usize;
        let mut v = if n == 8 {
            0
        } else {
            ((first & (127 >> n)) as u64) << (8 * n)
        };
        for (i, &b) in self.take(n)?.iter().enumerate() {
            v |= (b as u64) << (8 * i)
        }
        Ok(v)
    }
    fn count(&mut self, max: usize) -> Result<usize> {
        let n = self.number()?;
        ensure!(n <= max as u64, "7z count exceeds limit");
        Ok(n as usize)
    }
    fn bits(&mut self, n: usize) -> Result<Vec<bool>> {
        let data = self.take(n.div_ceil(8))?;
        Ok((0..n)
            .map(|i| data[i / 8] & (128 >> (i % 8)) != 0)
            .collect())
    }
    fn defined(&mut self, n: usize) -> Result<Vec<bool>> {
        if self.byte()? == 0 {
            self.bits(n)
        } else {
            Ok(vec![true; n])
        }
    }
    fn sums(&mut self, n: usize) -> Result<Vec<Option<u32>>> {
        self.defined(n)?
            .into_iter()
            .map(|v| {
                Ok(if v {
                    Some(self.0.read_u32::<Le>()?)
                } else {
                    None
                })
            })
            .collect()
    }
    fn folder(&mut self, segments: &mut impl Iterator<Item = Segment>) -> Result<Block> {
        let count = self.count(32)?;
        ensure!(count > 0);
        let mut b = Block::default();
        let mut inputs = 0;
        for _ in 0..count {
            let flags = self.byte()?;
            ensure!(flags & 192 == 0 && flags & 15 != 0);
            let id = self.take((flags & 15) as usize)?.to_vec();
            let n = if flags & 16 == 0 {
                1
            } else {
                let n = self.count(4)?;
                ensure!(n > 0 && self.number()? == 1);
                n
            };
            let props = if flags & 32 == 0 {
                vec![]
            } else {
                let m = self.count(65536)?;
                self.take(m)?.to_vec()
            };
            b.coders.push(Coder {
                id,
                props,
                inputs: n,
                start: inputs,
                size: 0,
            });
            inputs += n;
        }
        b.links = vec![None; inputs];
        let mut used = vec![false; count];
        for _ in 1..count {
            let i = self.count(inputs - 1)?;
            let o = self.count(count - 1)?;
            ensure!(b.links[i].is_none() && !used[o]);
            b.links[i] = Some(o);
            used[o] = true
        }
        b.last = used.iter().position(|v| !*v).context("7z cyclic folder")?;
        let n = inputs + 1 - count;
        for _ in 0..n {
            let i = if n == 1 {
                b.links
                    .iter()
                    .position(Option::is_none)
                    .context("missing 7z input")?
            } else {
                self.count(inputs - 1)?
            };
            ensure!(b.links[i].is_none() && !b.packed.iter().any(|v| v.0 == i));
            b.packed
                .push((i, segments.next().context("missing packed stream")?));
        }
        Ok(b)
    }
    pub fn streams(&mut self, end: u64) -> Result<Vec<Block>> {
        let mut tag = self.byte()?;
        if tag == 0 {
            return Ok(vec![]);
        }
        ensure!(tag == 6);
        let mut pos = self
            .number()?
            .checked_add(32)
            .context("7z offset overflow")?;
        let n = self.count(self.0.len().min(MAX_ENTRIES))?;
        ensure!(self.byte()? == 9);
        let mut parts = Vec::new();
        for _ in 0..n {
            let size = self.number()?;
            ensure!(pos <= end && size <= end - pos);
            parts.push(Segment {
                offset: pos,
                size,
                crc: None,
            });
            pos += size;
        }
        tag = self.byte()?;
        if tag == 10 {
            for (p, crc) in parts.iter_mut().zip(self.sums(n)?) {
                p.crc = crc
            }
            tag = self.byte()?
        }
        ensure!(tag == 0 && self.byte()? == 7 && self.byte()? == 11);
        let count = self.count(n)?;
        ensure!(self.byte()? == 0, "external folder table");
        let mut segments = parts.into_iter();
        let mut blocks = Vec::new();
        for _ in 0..count {
            blocks.push(self.folder(&mut segments)?)
        }
        ensure!(segments.next().is_none() && self.byte()? == 12);
        for b in &mut blocks {
            for c in &mut b.coders {
                c.size = self.number()?;
                ensure!(c.size <= 1 << 44)
            }
        }
        tag = self.byte()?;
        if tag == 10 {
            for (b, v) in blocks.iter_mut().zip(self.sums(count)?) {
                b.crc = v
            }
            tag = self.byte()?
        }
        ensure!(tag == 0);
        tag = self.byte()?;
        if tag == 8 {
            self.substreams(&mut blocks)?;
            tag = self.byte()?
        } else {
            for b in &mut blocks {
                b.members.push((b.size(), b.crc))
            }
        }
        ensure!(tag == 0);
        Ok(blocks)
    }
    fn substreams(&mut self, blocks: &mut [Block]) -> Result<()> {
        let mut tag = self.byte()?;
        let mut total = 0;
        for b in blocks.iter_mut() {
            let n = if tag == 13 {
                self.count(MAX_ENTRIES - total)?
            } else {
                1
            };
            total += n;
            b.members.resize(n, (0, None))
        }
        if tag == 13 {
            tag = self.byte()?
        }
        let mut required = 0;
        for b in blocks.iter_mut() {
            let n = b.members.len();
            let mut left = b.size();
            if n == 0 {
                ensure!(left == 0);
                continue;
            }
            ensure!(n == 1 || tag == 9);
            for (s, _) in &mut b.members[..n - 1] {
                *s = self.number()?;
                ensure!(*s <= left);
                left -= *s
            }
            b.members[n - 1].0 = left;
            if n == 1 && b.crc.is_some() {
                b.members[0].1 = b.crc
            } else {
                required += n
            }
        }
        if tag == 9 {
            tag = self.byte()?
        }
        if tag == 10 {
            let mut sums = self.sums(required)?.into_iter();
            for b in blocks {
                if b.members.len() != 1 || b.crc.is_none() {
                    for (_, crc) in &mut b.members {
                        *crc = sums.next().context("missing CRC")?
                    }
                }
            }
            tag = self.byte()?
        }
        ensure!(tag == 0);
        Ok(())
    }
    pub fn archive(mut self, end: u64) -> Result<Archive> {
        let mut a = Archive::default();
        let mut tag = self.byte()?;
        if tag == 2 {
            while self.byte()? != 0 {
                let n = self.count(self.0.len())?;
                self.take(n)?;
            }
            tag = self.byte()?
        }
        if tag == 4 {
            a.blocks = self.streams(end)?;
            tag = self.byte()?
        }
        if tag == 0 {
            ensure!(a.blocks.is_empty());
            return Ok(a);
        }
        ensure!(tag == 5, "unsupported 7z header section {tag}");
        let n = self.count(MAX_ENTRIES.min(self.0.len() / 2))?;
        let mut empty = vec![false; n];
        let mut files = vec![];
        let mut anti = vec![];
        a.files.resize_with(n, ArchiveEntry::default);
        loop {
            let prop = self.byte()?;
            if prop == 0 {
                break;
            }
            let len = self.count(self.0.len())?;
            let mut data = Cursor(self.take(len)?);
            match prop {
                14 => empty = data.bits(n)?,
                15 => files = data.bits(empty.iter().filter(|x| **x).count())?,
                16 => anti = data.bits(empty.iter().filter(|x| **x).count())?,
                17 => {
                    ensure!(data.byte()? == 0);
                    for e in &mut a.files {
                        let mut units = Vec::new();
                        loop {
                            let c = data.0.read_u16::<Le>()?;
                            if c == 0 {
                                break;
                            }
                            ensure!(units.len() < 65536);
                            units.push(c)
                        }
                        e.name = String::from_utf16(&units)?.replace('\\', "/");
                    }
                }
                20 | 21 => {
                    let present = data.defined(n)?;
                    ensure!(data.byte()? == 0);
                    for (e, set) in a.files.iter_mut().zip(present) {
                        if !set {
                            continue;
                        }
                        if prop == 20 {
                            e.has_last_modified_date = true;
                            e.last_modified_date = NtTime(data.0.read_u64::<Le>()?)
                        } else {
                            e.has_windows_attributes = true;
                            e.windows_attributes = data.0.read_u32::<Le>()?
                        }
                    }
                }
                18 | 19 | 24 | 25 => continue,
                _ => bail!("unsupported 7z file property {prop}"),
            }
            ensure!(data.0.is_empty())
        }
        ensure!(self.byte()? == 0 && self.0.is_empty());
        let mut members = a.blocks.iter().flat_map(|b| &b.members);
        let mut id = 0;
        for (e, is_empty) in a.files.iter_mut().zip(empty) {
            ensure!(!e.name.is_empty());
            e.has_stream = !is_empty;
            if is_empty {
                e.is_directory = !files.get(id).copied().unwrap_or(false);
                e.anti = anti.get(id).copied().unwrap_or(false);
                id += 1;
            } else {
                (e.size, e.crc) = *members.next().context("missing 7z member")?
            }
        }
        ensure!(members.next().is_none());
        Ok(a)
    }
}
