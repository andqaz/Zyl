//! Чтение метаблоков Brotli, контекстов литералов и ссылок LZ77.
//! История четырёх расстояний сохраняется между метаблоками одного потока.
use super::{COPY, GROUPS, INSERT, bits::Bits, dictionary, extra, invalid, prefix::Tree};
use std::io::Result;
const LUT: &[u8; 768] = include_bytes!("contexts.bin");
fn context(mode: usize, data: &[u8]) -> usize {
    let x = data.last().copied().unwrap_or(0) as usize;
    let y = data.get(data.len().wrapping_sub(2)).copied().unwrap_or(0) as usize;
    match mode {
        0 => x & 63,
        1 => x >> 2,
        2 => (LUT[x] | LUT[y + 256]) as usize,
        _ => ((LUT[x + 512] << 3) | LUT[y + 512]) as usize,
    }
}
struct Switch {
    n: usize,
    current: usize,
    previous: usize,
    left: usize,
    trees: Option<(Tree, Tree)>,
}
fn length(r: &mut Bits, tree: &Tree) -> Result<usize> {
    const BASE: [usize; 26] = [
        1, 5, 9, 13, 17, 25, 33, 41, 49, 65, 81, 97, 113, 145, 177, 209, 241, 305, 369, 497, 753,
        1265, 2289, 4337, 8433, 16625,
    ];
    let id = tree.symbol(r)?;
    let bits = if id == 25 {
        24
    } else {
        (BASE[id + 1] - BASE[id]).ilog2() as usize
    };
    Ok(BASE[id] + r.get(bits)?)
}
impl Switch {
    fn read(r: &mut Bits) -> Result<Self> {
        let n = r.count()?;
        let mut left = usize::MAX;
        let trees = if n > 1 {
            let types = Tree::read(r, n + 2)?;
            let counts = Tree::read(r, 26)?;
            left = length(r, &counts)?;
            Some((types, counts))
        } else {
            None
        };
        Ok(Self {
            n,
            current: 0,
            previous: 1,
            left,
            trees,
        })
    }
    fn next(&mut self, r: &mut Bits) -> Result<usize> {
        if self.left == 0 {
            let (types, counts) = self.trees.as_ref().ok_or_else(invalid)?;
            let t = match types.symbol(r)? {
                0 => self.previous,
                1 => (self.current + 1) % self.n,
                v => v - 2,
            };
            self.previous = self.current;
            self.current = t;
            self.left = length(r, counts)?;
        }
        self.left -= 1;
        Ok(self.current)
    }
}

fn mapping(r: &mut Bits, size: usize) -> Result<(usize, Vec<u8>)> {
    let n = r.count()?;
    if n == 1 {
        return Ok((1, vec![0; size]));
    }
    let max = if r.get(1)? == 1 { 1 + r.get(4)? } else { 0 };
    let tree = Tree::read(r, n + max)?;
    let mut map = Vec::with_capacity(size);
    while map.len() < size {
        let s = tree.symbol(r)?;
        if s == 0 {
            map.push(0)
        } else if s <= max {
            let len = (1 << s) + r.get(s)?;
            if len > size - map.len() {
                return Err(invalid());
            }
            map.resize(map.len() + len, 0);
        } else {
            map.push((s - max) as u8)
        }
    }
    if r.get(1)? == 1 {
        let mut mtf: [u8; 256] = std::array::from_fn(|i| i as u8);
        for v in &mut map {
            let i = *v as usize;
            *v = mtf[i];
            mtf[..=i].rotate_right(1);
        }
    }
    Ok((n, map))
}
fn distance(
    r: &mut Bits,
    code: usize,
    direct: usize,
    post: usize,
    cache: [usize; 4],
) -> Result<usize> {
    if code < 4 {
        return Ok(cache[code]);
    }
    if code < 16 {
        let k = code - 4;
        let x = cache[k / 6];
        let delta = (k % 6) / 2 + 1;
        return if k & 1 == 0 {
            x.checked_sub(delta).filter(|&d| d > 0).ok_or_else(invalid)
        } else {
            Ok(x + delta)
        };
    }
    if code < 16 + direct {
        return Ok(code - 15);
    }
    let x = code - 16 - direct;
    let h = x >> post;
    let bits = h / 2 + 1;
    let base = ((2 + (h & 1)) << bits) - 4;
    Ok((((base + r.get(bits)?) << post) | (x & ((1 << post) - 1))) + direct + 1)
}
fn trees(r: &mut Bits, count: usize, n: usize) -> Result<Vec<Tree>> {
    (0..count).map(|_| Tree::read(r, n)).collect()
}
fn compressed(
    r: &mut Bits,
    out: &mut Vec<u8>,
    end: usize,
    window: usize,
    cache: &mut [usize; 4],
) -> Result<()> {
    let mut lit = Switch::read(r)?;
    let mut cmd = Switch::read(r)?;
    let mut dist = Switch::read(r)?;
    let post = r.get(2)?;
    let direct = r.get(4)? << post;
    let modes = (0..lit.n).map(|_| r.get(2)).collect::<Result<Vec<_>>>()?;
    let (nl, lmap) = mapping(r, 64 * lit.n)?;
    let (nd, dmap) = mapping(r, 4 * dist.n)?;
    let literals = trees(r, nl, 256)?;
    let commands = trees(r, cmd.n, 704)?;
    let distances = trees(r, nd, 16 + direct + (48 << post))?;
    while out.len() < end {
        let start = out.len();
        let c = commands[cmd.next(r)?].symbol(r)?;
        let (i, j) = GROUPS[c / 64];
        let a = i + ((c >> 3) & 7);
        let b = j + (c & 7);
        let insert = INSERT[a] + r.get(extra(&INSERT, a))?;
        let copy = COPY[b] + r.get(extra(&COPY, b))?;
        if insert > end - out.len() {
            return Err(invalid());
        }
        for _ in 0..insert {
            let t = lit.next(r)?;
            let tree = if nl == 1 {
                0
            } else {
                lmap[t * 64 + context(modes[t], out)] as usize
            };
            out.push(literals[tree].symbol(r)? as u8);
        }
        if out.len() == end {
            break;
        }
        let code = if c < 128 {
            0
        } else {
            let tree = dmap[dist.next(r)? * 4 + (copy - 2).min(3)];
            distances[tree as usize].symbol(r)?
        };
        let d = distance(r, code, direct, post, *cache)?;
        let avail = window.min(out.len());
        if d > avail {
            dictionary::append(out, copy, d - avail - 1, end)?;
            if start == out.len() {
                return Err(invalid());
            }
        } else {
            if copy > end - out.len() {
                return Err(invalid());
            }
            if code != 0 {
                cache.rotate_right(1);
                cache[0] = d;
            }
            let from = out.len() - d;
            if d == 1 {
                out.resize(out.len() + copy, out[from])
            } else {
                let mut remaining = copy;
                while remaining > 0 {
                    let len = remaining.min(out.len() - from);
                    out.extend_from_within(from..from + len);
                    remaining -= len;
                }
            }
        }
    }
    Ok(())
}
/// Распаковывает один поток Brotli в пределах лимита блока ZYL.
/// Отвергает превышение лимита, незавершённые коды и данные после конца.
pub fn decompress(data: &[u8], limit: usize) -> Result<Vec<u8>> {
    let mut r = Bits { data, pos: 0 };
    let bits = if r.get(1)? == 0 {
        16
    } else {
        match r.get(3)? {
            0 => match r.get(3)? {
                0 => 17,
                1 => return Err(invalid()),
                k => 8 + k,
            },
            k => 17 + k,
        }
    };
    let window = (1 << bits) - 16;
    let mut cache = [4, 11, 15, 16];
    let mut out = Vec::with_capacity(limit.min(1 << 20));
    loop {
        let last = r.get(1)? != 0;
        if last && r.get(1)? != 0 {
            break;
        }
        let n = r.get(2)?;
        if n == 3 {
            if r.get(1)? != 0 {
                return Err(invalid());
            }
            let width = r.get(2)?;
            let v = r.get(8 * width)?;
            if width > 1 && v >> (8 * (width - 1)) == 0 {
                return Err(invalid());
            }
            r.raw(if width == 0 { 0 } else { v + 1 })?;
        } else {
            let v = r.get(16 + 4 * n)?;
            if n > 0 && v >> (12 + 4 * n) == 0 {
                return Err(invalid());
            }
            let len = v + 1;
            if len > limit - out.len() {
                return Err(invalid());
            }
            if !last && r.get(1)? != 0 {
                out.extend_from_slice(r.raw(len)?)
            } else {
                let end = out.len() + len;
                compressed(&mut r, &mut out, end, window, &mut cache)?;
            }
        }
        if last {
            break;
        }
    }
    r.align()?;
    if r.pos / 8 != data.len() {
        return Err(invalid());
    }
    Ok(out)
}
