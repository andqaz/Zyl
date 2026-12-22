//! Контрольные суммы xxHash32 для заголовка, блоков и всего кадра LZ4.
//! Состояние хранит только незавершённую полосу из шестнадцати байтов.
const P1: u32 = 2654435761;
const P2: u32 = 2246822519;
const P3: u32 = 3266489917;
const P4: u32 = 668265263;
const P5: u32 = 374761393;
fn word(b: &[u8]) -> u32 {
    u32::from_le_bytes([b[0], b[1], b[2], b[3]])
}
fn stripe(state: &mut [u32; 4], bytes: &[u8]) {
    for (v, w) in state.iter_mut().zip(bytes.chunks_exact(4)) {
        *v = v
            .wrapping_add(word(w).wrapping_mul(P2))
            .rotate_left(13)
            .wrapping_mul(P1);
    }
}
pub(super) struct Hash {
    lanes: [u32; 4],
    len: u64,
    tail: [u8; 16],
}
impl Default for Hash {
    fn default() -> Self {
        Self {
            lanes: [P1.wrapping_add(P2), P2, 0, P1.wrapping_neg()],
            len: 0,
            tail: [0; 16],
        }
    }
}
impl Hash {
    pub(super) fn add(&mut self, mut bytes: &[u8]) {
        let pos = self.len as usize & 15;
        self.len += bytes.len() as u64;
        if pos != 0 {
            let n = bytes.len().min(16 - pos);
            self.tail[pos..pos + n].copy_from_slice(&bytes[..n]);
            if pos + n < 16 {
                return;
            }
            stripe(&mut self.lanes, &self.tail);
            bytes = &bytes[n..];
        }
        let mut pieces = bytes.chunks_exact(16);
        for part in &mut pieces {
            stripe(&mut self.lanes, part)
        }
        self.tail[..pieces.remainder().len()].copy_from_slice(pieces.remainder());
    }
    pub(super) fn value(&self) -> u32 {
        let [a, b, c, d] = self.lanes;
        let seed = if self.len < 16 {
            P5
        } else {
            a.rotate_left(1)
                .wrapping_add(b.rotate_left(7))
                .wrapping_add(c.rotate_left(12))
                .wrapping_add(d.rotate_left(18))
        };
        let mut h = seed.wrapping_add(self.len as u32);
        let mut words = self.tail[..self.len as usize & 15].chunks_exact(4);
        for w in &mut words {
            h = h
                .wrapping_add(word(w).wrapping_mul(P3))
                .rotate_left(17)
                .wrapping_mul(P4)
        }
        for &v in words.remainder() {
            h = h
                .wrapping_add((v as u32).wrapping_mul(P5))
                .rotate_left(11)
                .wrapping_mul(P1)
        }
        h = (h ^ (h >> 15)).wrapping_mul(P2);
        h = (h ^ (h >> 13)).wrapping_mul(P3);
        h ^ (h >> 16)
    }
}
pub(super) fn sum(data: &[u8]) -> u32 {
    let mut h = Hash::default();
    h.add(data);
    h.value()
}
