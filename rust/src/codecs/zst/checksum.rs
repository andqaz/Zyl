//! Инкрементальный xxHash64 с нулевым начальным значением.
//! Кадр Zstandard хранит младшие 32 бита результата.
use super::bits::little;
const A: u64 = 11400714785074694791;
const B: u64 = 14029467366897019727;
const C: u64 = 1609587929392839161;
const D: u64 = 9650029242287828579;
const E: u64 = 2870177450012600261;
fn round(h: u64, v: u64) -> u64 {
    h.wrapping_add(v.wrapping_mul(B))
        .rotate_left(31)
        .wrapping_mul(A)
}
fn stripe(state: &mut [u64; 4], bytes: &[u8]) {
    for (h, v) in state.iter_mut().zip(bytes.chunks_exact(8)) {
        *h = round(*h, little(v))
    }
}
pub(super) struct Hash {
    state: [u64; 4],
    len: u64,
    tail: [u8; 32],
}
impl Default for Hash {
    fn default() -> Self {
        Self {
            state: [A.wrapping_add(B), B, 0, A.wrapping_neg()],
            len: 0,
            tail: [0; 32],
        }
    }
}
impl Hash {
    pub fn add(&mut self, mut bytes: &[u8]) {
        let pos = self.len as usize % 32;
        self.len += bytes.len() as u64;
        if pos != 0 {
            let n = bytes.len().min(32 - pos);
            self.tail[pos..pos + n].copy_from_slice(&bytes[..n]);
            if pos + n < 32 {
                return;
            }
            stripe(&mut self.state, &self.tail);
            bytes = &bytes[n..]
        }
        let mut groups = bytes.chunks_exact(32);
        for part in &mut groups {
            stripe(&mut self.state, part)
        }
        self.tail[..groups.remainder().len()].copy_from_slice(groups.remainder())
    }
    pub fn value(&self) -> u32 {
        let mut h = E;
        if self.len >= 32 {
            h = 0;
            for (v, rot) in self.state.into_iter().zip([1, 7, 12, 18]) {
                h = h.wrapping_add(v.rotate_left(rot))
            }
            for v in self.state {
                h = (h ^ round(0, v)).wrapping_mul(A).wrapping_add(D)
            }
        }
        h = h.wrapping_add(self.len);
        let mut words = self.tail[..self.len as usize % 32].chunks_exact(8);
        for v in &mut words {
            h = (h ^ round(0, little(v)))
                .rotate_left(27)
                .wrapping_mul(A)
                .wrapping_add(D)
        }
        let mut rem = words.remainder();
        if rem.len() >= 4 {
            h = (h ^ little(&rem[..4]).wrapping_mul(A))
                .rotate_left(23)
                .wrapping_mul(B)
                .wrapping_add(C);
            rem = &rem[4..]
        }
        for &v in rem {
            h = (h ^ (v as u64).wrapping_mul(E))
                .rotate_left(11)
                .wrapping_mul(A)
        }
        h = (h ^ (h >> 33)).wrapping_mul(B);
        h = (h ^ (h >> 29)).wrapping_mul(C);
        (h ^ (h >> 32)) as u32
    }
}
