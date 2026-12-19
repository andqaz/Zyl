//! Декодирование последовательностей Zstandard с историей трёх смещений.
//! Размеры проверяются до копирования, в том числе для перекрывающихся ссылок.
use super::{bits::*, fse::*, invalid, literals::Tree};
use std::io;
pub(super) const LBASE: [usize; 36] = [
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 18, 20, 22, 24, 28, 32, 40, 48, 64,
    128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536,
];
pub(super) const LBITS: [usize; 36] = [
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11,
    12, 13, 14, 15, 16,
];
pub(super) fn match_length(code: usize) -> (usize, usize) {
    if code < 32 {
        return (code + 3, 0);
    }
    let i = code - 32;
    if i < 12 {
        return (
            [35, 37, 39, 41, 43, 47, 51, 59, 67, 83, 99, 131][i],
            [1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 7][i],
        );
    }
    let n = code - 36;
    ((1 << n) + 3, n)
}
fn table(
    src: &mut &[u8],
    mode: usize,
    t: &mut Table,
    defaults: &[i16],
    max: usize,
) -> io::Result<()> {
    let offset = max == 31;
    *t = match mode & 3 {
        0 => Table::build(if offset { 5 } else { 6 }, defaults)?,
        1 => {
            let v = field(src, 1)?;
            if v > max {
                return Err(invalid());
            }
            Table::constant(v)
        }
        2 => Table::parse(src, max, if offset { 8 } else { 9 })?,
        _ => {
            return if t.states.is_empty() {
                Err(invalid())
            } else {
                Ok(())
            };
        }
    };
    Ok(())
}
#[derive(Default)]
pub(super) struct State {
    tree: Tree,
    literals: Vec<u8>,
    ll: Table,
    ml: Table,
    of: Table,
    pub offsets: [usize; 3],
}
impl State {
    fn distance(&mut self, v: usize, empty: bool) -> io::Result<usize> {
        let [a, b, c] = self.offsets;
        if v > 3 {
            self.offsets = [v - 3, a, b];
            return Ok(v - 3);
        }
        self.offsets = match v + usize::from(empty) {
            1 => [a, b, c],
            2 => [b, a, c],
            3 => [c, a, b],
            4 if a > 1 => [a - 1, a, b],
            _ => return Err(invalid()),
        };
        Ok(self.offsets[0])
    }
    pub fn block(
        &mut self,
        mut src: &[u8],
        out: &mut Vec<u8>,
        limit: usize,
        window: usize,
    ) -> io::Result<()> {
        self.tree.section(&mut src, &mut self.literals)?;
        let n = match field(&mut src, 1)? {
            255 => field(&mut src, 2)? + 0x7f00,
            k if k >= 128 => (k - 128) * 256 + field(&mut src, 1)?,
            k => k,
        };
        let mut pos = 0;
        if n > 0 {
            let mode = field(&mut src, 1)?;
            if mode & 3 != 0 {
                return Err(invalid());
            }
            table(&mut src, mode >> 6, &mut self.ll, &LL, 35)?;
            table(&mut src, mode >> 4, &mut self.of, &OF, 31)?;
            table(&mut src, mode >> 2, &mut self.ml, &ML, 52)?;
            let mut r = Reverse::new(src)?;
            let mut ll = r.read(self.ll.log)?;
            let mut of = r.read(self.of.log)?;
            let mut ml = r.read(self.ml.log)?;
            for index in 0..n {
                let l = self.ll.states[ll];
                let o = self.of.states[of];
                let m = self.ml.states[ml];
                let off = (1 << o.sym) + r.read(o.sym)?;
                let (base, bits) = match_length(m.sym);
                let len = base + r.read(bits)?;
                let lit = LBASE[l.sym] + r.read(LBITS[l.sym])?;
                let dist = self.distance(off, lit == 0)?;
                if lit + len > limit - out.len() || dist > window {
                    return Err(invalid());
                }
                out.extend_from_slice(self.literals.get(pos..pos + lit).ok_or_else(invalid)?);
                pos += lit;
                let from = out.len().checked_sub(dist).ok_or_else(invalid)?;
                if dist == 1 {
                    out.resize(out.len() + len, out[from])
                } else {
                    let mut left = len;
                    while left > 0 {
                        let count = left.min(out.len() - from);
                        out.extend_from_within(from..from + count);
                        left -= count
                    }
                }
                if index + 1 < n {
                    ll = l.base + r.read(l.bits)?;
                    ml = m.base + r.read(m.bits)?;
                    of = o.base + r.read(o.bits)?;
                }
            }
            if r.left != 0 {
                return Err(invalid());
            }
        } else if !src.is_empty() {
            return Err(invalid());
        }
        if self.literals.len() - pos > limit - out.len() {
            return Err(invalid());
        }
        out.extend_from_slice(&self.literals[pos..]);
        Ok(())
    }
}
