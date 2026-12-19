//! Потоковый RFC 1951 для ZIP, GZIP, CAB и восстановления.
//! Забирает из входа ровно байты блока, не затрагивая трейлер контейнера.
use super::{copy_match, deflate::*};
use anyhow::{Context, Result, bail, ensure};
use std::io::{self, BufRead, Read};
struct Bits<'a> {
    src: &'a mut dyn BufRead,
    value: u32,
    bits: usize,
}
impl Bits<'_> {
    #[inline]
    fn pull(&mut self) -> Result<()> {
        let byte = *self.src.fill_buf()?.first().context("short DEFLATE")?;
        self.src.consume(1);
        self.value |= u32::from(byte) << self.bits;
        self.bits += 8;
        Ok(())
    }
    fn pop(&mut self, n: usize) -> Result<usize> {
        while self.bits < n {
            self.pull()?;
        }
        let v = self.value as usize & ((1 << n) - 1);
        self.value >>= n;
        self.bits -= n;
        Ok(v)
    }
}
struct Tree {
    lookup: Vec<u16>,
    mask: usize,
}
impl Tree {
    fn new(lens: &[u8], strict: bool) -> Result<Self> {
        let max = *lens.iter().max().unwrap_or(&0);
        let mut lookup = vec![0; 1 << max];
        let mut code = 0usize;
        for len in 1..=max {
            code *= 2;
            for (symbol, &bits) in lens.iter().enumerate() {
                if bits != len {
                    continue;
                }
                ensure!(code < 1 << len, "oversubscribed DEFLATE tree");
                let first = code.reverse_bits() >> (usize::BITS - u32::from(len));
                for k in (first..lookup.len()).step_by(1 << len) {
                    lookup[k] = (symbol as u16) << 4 | u16::from(len)
                }
                code += 1;
            }
        }
        ensure!(
            code == lookup.len() || (!strict && max <= 1),
            "incomplete DEFLATE tree"
        );
        Ok(Self {
            mask: lookup.len() - 1,
            lookup,
        })
    }
    #[inline]
    fn get(&self, b: &mut Bits) -> Result<usize> {
        loop {
            let v = self.lookup[b.value as usize & self.mask] as usize;
            let len = v & 15;
            if len != 0 && len <= b.bits {
                b.value >>= len;
                b.bits -= len;
                return Ok(v >> 4);
            }
            ensure!(b.bits < 15, "invalid DEFLATE code");
            b.pull()?;
        }
    }
}
fn dynamic(b: &mut Bits) -> Result<(Tree, Tree)> {
    let n = b.pop(5)? + 257;
    let d = b.pop(5)? + 1;
    let m = b.pop(4)? + 4;
    ensure!(n <= 286 && d <= 32);
    let mut aux = [0; 19];
    for &i in &ORDER[..m] {
        aux[i] = b.pop(3)? as u8
    }
    let codes = Tree::new(&aux, true)?;
    let mut lengths = Vec::with_capacity(n + d);
    while lengths.len() < n + d {
        let (v, count) = match codes.get(b)? {
            16 => (*lengths.last().context("missing length")?, b.pop(2)? + 3),
            17 => (0, b.pop(3)? + 3),
            18 => (0, b.pop(7)? + 11),
            k => (k as u8, 1),
        };
        ensure!(lengths.len() + count <= n + d);
        lengths.resize(lengths.len() + count, v)
    }
    ensure!(lengths[256] != 0);
    Ok((
        Tree::new(&lengths[..n], false)?,
        Tree::new(&lengths[n..], false)?,
    ))
}

enum Block {
    Start,
    Stored(usize),
    Fixed,
    Dynamic(Tree, Tree),
    End,
}

/// Поток DEFLATE с окном 32 КиБ. Вход остаётся доступен после BFINAL.
pub struct DeflateDecoder<R> {
    reader: R,
    block: Block,
    last: bool,
    value: u32,
    bits: usize,
    output: Vec<u8>,
    cursor: usize,
}
impl<R: BufRead> DeflateDecoder<R> {
    /// Начинает с пустого словаря.
    pub fn new(reader: R) -> Self {
        Self::with_history(reader, &[])
    }
    fn with_history(reader: R, history: &[u8]) -> Self {
        Self {
            reader,
            block: Block::Start,
            last: false,
            value: 0,
            bits: 0,
            output: history.to_vec(),
            cursor: history.len(),
        }
    }
    /// Возвращает исходный поток и непрочитанные байты контейнера.
    pub fn into_inner(self) -> R {
        self.reader
    }
    fn fill(&mut self) -> Result<()> {
        crate::checkpoint()?;
        if self.cursor > 32768 {
            self.output.copy_within(self.cursor - 32768.., 0);
            self.output.truncate(32768);
            self.cursor = 32768;
        }
        let mut b = Bits {
            src: &mut self.reader,
            value: self.value,
            bits: self.bits,
        };
        while self.output.len() - self.cursor < 65536 {
            match &mut self.block {
                Block::End => break,
                Block::Start => {
                    self.last = b.pop(1)? != 0;
                    self.block = match b.pop(2)? {
                        0 => {
                            b.bits = 0;
                            b.value = 0;
                            let n = b.pop(16)?;
                            ensure!(b.pop(16)? == n ^ 65535);
                            Block::Stored(n)
                        }
                        1 => Block::Fixed,
                        2 => {
                            let (lit, dist) = dynamic(&mut b)?;
                            Block::Dynamic(lit, dist)
                        }
                        _ => bail!("reserved DEFLATE block"),
                    };
                    continue;
                }
                Block::Stored(n) => {
                    let start = self.output.len();
                    self.output.resize(start + *n, 0);
                    b.src.read_exact(&mut self.output[start..])?;
                }
                block => {
                    let (lit, dist) = match block {
                        Block::Dynamic(a, d) => (&*a, &*d),
                        _ => {
                            static FIXED: std::sync::OnceLock<(Tree, Tree)> =
                                std::sync::OnceLock::new();
                            let t = FIXED.get_or_init(|| {
                                (
                                    Tree::new(&fixed(), true).unwrap(),
                                    Tree::new(&[5; 32], true).unwrap(),
                                )
                            });
                            (&t.0, &t.1)
                        }
                    };
                    let sym = lit.get(&mut b)?;
                    if sym < 256 {
                        self.output.push(sym as u8);
                        continue;
                    }
                    if sym != 256 {
                        ensure!(sym <= 285);
                        let i = sym - 257;
                        let n = LENGTH[i] + b.pop(LBITS[i])?;
                        let j = dist.get(&mut b)?;
                        ensure!(j < 30);
                        let back = DISTANCE[j] + b.pop(DBITS[j])?;
                        ensure!(back <= self.output.len(), "invalid DEFLATE distance");
                        copy_match(&mut self.output, back, n);
                        continue;
                    }
                }
            }
            self.block = if self.last { Block::End } else { Block::Start };
        }
        self.value = b.value;
        self.bits = b.bits;
        Ok(())
    }
}
impl<R: BufRead> Read for DeflateDecoder<R> {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        if buf.is_empty() {
            return Ok(0);
        }
        if self.output.len() == self.cursor {
            self.fill().map_err(io::Error::other)?;
        }
        let n = (&self.output[self.cursor..]).read(buf)?;
        self.cursor += n;
        Ok(n)
    }
}
/// Декодирует ровно один MSZIP-блок с предыдущим словарём.
pub fn mszip(bytes: &[u8], history: &[u8], size: usize) -> Result<Vec<u8>> {
    ensure!(history.len() <= 32768 && size <= 32768);
    let mut d = DeflateDecoder::with_history(bytes, history);
    let mut result = vec![0; size];
    d.read_exact(&mut result)?;
    ensure!(
        d.read(&mut [0])? == 0 && d.into_inner().is_empty(),
        "invalid MSZIP extent"
    );
    Ok(result)
}
