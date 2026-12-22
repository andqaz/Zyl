//! Обратная запись последовательностей Zstandard через таблицы FSE.
//! Кодировщик получает переходы из тех же распределений, что и декодер.
use super::{fse::*, invalid, sequences::*};
use std::{io, sync::OnceLock};
pub(super) struct Sequence {
    pub lit: usize,
    pub len: usize,
    pub off: usize,
}
pub(super) struct Bits<'a> {
    pub out: &'a mut Vec<u8>,
    pub pending: u64,
    pub n: usize,
}
impl Bits<'_> {
    pub fn push(&mut self, n: usize, v: usize) {
        debug_assert!(v < 1 << n);
        self.pending |= (v as u64) << self.n;
        self.n += n;
        while self.n >= 8 {
            self.out.push(self.pending as u8);
            self.pending >>= 8;
            self.n -= 8
        }
    }
}
pub(super) struct Map {
    log: usize,
    links: Vec<Vec<(usize, Entry)>>,
}
impl Map {
    pub(super) fn new(log: usize, dist: &[i16]) -> Self {
        let t = Table::build(log, dist).expect("standard FSE distribution");
        let mut links = vec![Vec::new(); dist.len()];
        for (id, e) in t.states.into_iter().enumerate() {
            links[e.sym].push((id, e))
        }
        Self { log, links }
    }
    fn choose(
        out: &mut Vec<u8>,
        mode: usize,
        hist: &[usize],
        defaults: &[i16],
        log: usize,
    ) -> Option<Self> {
        use super::distribution::{header, normalize, price};
        if hist.iter().filter(|&&v| v != 0).count() == 1 {
            let sym = hist.iter().position(|&v| v != 0)?;
            out.push(sym as u8);
            out[mode / 8] |= 1 << (mode % 8);
            let mut links = vec![vec![]; sym + 1];
            links[sym].push((0, Entry::default()));
            return Some(Self { log: 0, links });
        }
        let start = out.len();
        let freq = normalize(hist, log + 1);
        header(out, log + 1, &freq);
        if price(hist, &freq, log + 1) + 8 * (out.len() - start) + 4 >= price(hist, defaults, log) {
            out.truncate(start);
            return None;
        }
        out[mode / 8] |= 2 << (mode % 8);
        Some(Self::new(log + 1, &freq))
    }
    pub(super) fn encode(
        &self,
        sym: usize,
        next: Option<usize>,
        bits: &mut Bits,
    ) -> io::Result<usize> {
        for &(id, entry) in self.links.get(sym).ok_or_else(invalid)? {
            if let Some(v) = next {
                if v < entry.base || v >= entry.base + (1 << entry.bits) {
                    continue;
                }
                bits.push(entry.bits, v - entry.base)
            }
            return Ok(id);
        }
        Err(invalid())
    }
}
fn literal_header(out: &mut Vec<u8>, n: usize, kind: usize) {
    let (v, width) = if n < 32 {
        (n << 3, 1)
    } else if n < 4096 {
        ((n << 4) | 4, 2)
    } else {
        ((n << 4) | 12, 3)
    };
    out.extend_from_slice(&(v | kind).to_le_bytes()[..width])
}
pub(super) fn section(lits: &[u8], sequences: &[Sequence], out: &mut Vec<u8>) -> io::Result<()> {
    static TABLES: OnceLock<[Map; 3]> = OnceLock::new();
    let [ll, ml, of] =
        TABLES.get_or_init(|| [Map::new(6, &LL), Map::new(6, &ML), Map::new(5, &OF)]);
    if lits.len() > 1 && lits.iter().all(|v| *v == lits[0]) {
        literal_header(out, lits.len(), 1);
        out.push(lits[0])
    } else {
        if !super::encode_literals::write(lits, out)? {
            literal_header(out, lits.len(), 0);
            out.extend_from_slice(lits)
        }
    }
    let n = sequences.len();
    if n < 128 {
        out.push(n as u8)
    } else if n < 0x7f00 {
        out.extend_from_slice(&((n | 0x8000) as u16).to_be_bytes())
    } else {
        out.push(255);
        out.extend_from_slice(&((n - 0x7f00) as u16).to_le_bytes())
    }
    if n == 0 {
        return Ok(());
    }
    let pos = out.len() * 8;
    out.push(0);
    let mut lh = [0usize; 36];
    let mut mh = [0usize; 53];
    let mut oh = [0usize; 29];
    let mut symbols = Vec::with_capacity(n);
    for s in sequences {
        let lc = LBASE.partition_point(|v| *v <= s.lit) - 1;
        let mc = if s.len < 35 {
            s.len - 3
        } else if s.len >= 259 {
            (s.len - 3).ilog2() as usize + 36
        } else {
            (32..44)
                .rev()
                .find(|&k| match_length(k).0 <= s.len)
                .ok_or_else(invalid)?
        };
        let oc = s.off.ilog2() as usize;
        symbols.push([lc as u8, mc as u8, oc as u8]);
        lh[lc] += 1;
        mh[mc] += 1;
        oh[oc] += 1;
    }
    let (lt, ot, mt) = if n >= 32 {
        (
            Map::choose(out, pos + 6, &lh, &LL, 6),
            Map::choose(out, pos + 4, &oh, &OF, 5),
            Map::choose(out, pos + 2, &mh, &ML, 6),
        )
    } else {
        (None, None, None)
    };
    let ll = lt.as_ref().unwrap_or(ll);
    let of = ot.as_ref().unwrap_or(of);
    let ml = mt.as_ref().unwrap_or(ml);
    let mut bits = Bits {
        out,
        pending: 0,
        n: 0,
    };
    let (mut l, mut m, mut o) = (None, None, None);
    for (s, codes) in sequences.iter().zip(symbols).rev() {
        let [lc, mc, oc] = codes.map(usize::from);
        o = Some(of.encode(oc, o, &mut bits)?);
        m = Some(ml.encode(mc, m, &mut bits)?);
        l = Some(ll.encode(lc, l, &mut bits)?);
        bits.push(LBITS[lc], s.lit - LBASE[lc]);
        let (base, width) = match_length(mc);
        bits.push(width, s.len - base);
        bits.push(oc, s.off - (1 << oc))
    }
    bits.push(ml.log, m.ok_or_else(invalid)?);
    bits.push(of.log, o.ok_or_else(invalid)?);
    bits.push(ll.log, l.ok_or_else(invalid)?);
    bits.out.push(bits.pending as u8 | (1 << bits.n));
    Ok(())
}
