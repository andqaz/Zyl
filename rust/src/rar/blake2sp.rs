//! Контрольная сумма RAR5 с восемью ветвями BLAKE2s. Каждый лист получает
//! каждый восьмой блок, корневой узел обрабатывает восемь 32-байтовых хешей.
const IV: [u32; 8] = [
    0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
];
const ORDER: [[usize; 16]; 10] = [
    [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15],
    [14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3],
    [11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4],
    [7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8],
    [9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13],
    [2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9],
    [12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11],
    [13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10],
    [6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5],
    [10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0],
];

#[inline(always)]
fn mix(v: &mut [u32; 16], [a, b, c, d]: [usize; 4], x: u32, y: u32) {
    for (m, s, t) in [(x, 16, 12), (y, 8, 7)] {
        v[a] = v[a].wrapping_add(v[b]).wrapping_add(m);
        v[d] = (v[d] ^ v[a]).rotate_right(s);
        v[c] = v[c].wrapping_add(v[d]);
        v[b] = (v[b] ^ v[c]).rotate_right(t);
    }
}

struct Lane {
    h: [u32; 8],
    pending: [u8; 64],
    used: usize,
    count: u64,
    last_node: bool,
}

impl Lane {
    fn new(lane: usize, root: bool) -> Self {
        let mut h = IV;
        h[0] ^= 0x02080020;
        h[2] ^= lane as u32;
        h[3] ^= 0x20000000 | (u32::from(root) << 16);
        Self {
            h,
            pending: [0; 64],
            used: 0,
            count: 0,
            last_node: root || lane == 7,
        }
    }

    fn push(&mut self, data: &[u8]) {
        // Полный блок может оказаться последним для этой ветви.
        if self.used == 64 {
            self.compress(false);
            self.used = 0;
        }
        self.pending[self.used..self.used + data.len()].copy_from_slice(data);
        self.used += data.len();
    }

    fn compress(&mut self, last: bool) {
        self.count += self.used as u64;
        let count = self.count;
        let h = &mut self.h;
        let block = &self.pending;
        let m: [u32; 16] = std::array::from_fn(|i| {
            u32::from_le_bytes(block[4 * i..4 * i + 4].try_into().unwrap())
        });
        let mut v = [0u32; 16];
        v[..8].copy_from_slice(h);
        v[8..].copy_from_slice(&IV);
        v[12] ^= count as u32;
        v[13] ^= (count >> 32) as u32;
        if last {
            v[14] = !v[14];
            if self.last_node {
                v[15] = !v[15]
            }
        }
        for s in ORDER {
            for i in 0..4 {
                mix(
                    &mut v,
                    [i, i + 4, i + 8, i + 12],
                    m[s[2 * i]],
                    m[s[2 * i + 1]],
                )
            }
            for i in 0..4 {
                mix(
                    &mut v,
                    [i, 4 + (i + 1) % 4, 8 + (i + 2) % 4, 12 + (i + 3) % 4],
                    m[s[8 + 2 * i]],
                    m[s[9 + 2 * i]],
                )
            }
        }
        for i in 0..8 {
            h[i] ^= v[i] ^ v[i + 8]
        }
    }
    fn finish(mut self) -> [u8; 32] {
        self.pending[self.used..].fill(0);
        self.compress(true);
        std::array::from_fn(|i| self.h[i / 4].to_le_bytes()[i % 4])
    }
}

/// Потоковый BLAKE2sp удерживает один незавершённый блок на ветвь.
pub(super) struct Hasher {
    lanes: [Lane; 8],
    lane: usize,
}
impl Hasher {
    pub(super) fn new() -> Self {
        Self {
            lanes: std::array::from_fn(|i| Lane::new(i, false)),
            lane: 0,
        }
    }
    pub(super) fn update(&mut self, mut data: &[u8]) {
        while !data.is_empty() {
            let lane = &mut self.lanes[self.lane];
            let n = data.len().min(64 - lane.used % 64);
            lane.push(&data[..n]);
            if lane.used == 64 {
                self.lane = (self.lane + 1) % 8;
            }
            data = &data[n..];
        }
    }
    pub(super) fn finish(self) -> [u8; 32] {
        let mut root = Lane::new(0, true);
        for lane in self.lanes {
            root.push(&lane.finish());
        }
        root.finish()
    }
}

pub(super) fn digest(input: &[u8]) -> [u8; 32] {
    let mut h = Hasher::new();
    h.update(input);
    h.finish()
}

#[cfg(test)]
mod tests {
    #[test]
    fn reference_tree_hashes() {
        // Независимые векторы hashlib.blake2s для пустых, полных и неполных ветвей.
        for (n, expected) in [
            (
                0,
                "dd0e891776933f43c7d032b08a917e25741f8aa9a12c12e1cac8801500f2ca4f",
            ),
            (
                1,
                "a6b9eecc25227ad788c99d3f236debc8da408849e9a5178978727a81457f7239",
            ),
            (
                64,
                "52603b6cbfad4966cb044cb267568385cf35f21e6c45cf30aed19832cb51e9f5",
            ),
            (
                512,
                "8d9e357863298dd8364b7caf4234317f8a49f180d788b7abffb521925f1e1ff1",
            ),
            (
                513,
                "8a4bc3330497e681f15daf24fc496044a1c32bf0a837a210399e1ae4af7e92be",
            ),
            (
                2025,
                "fc49f8e43856cd3d8d79efebeeac267728eda8dc04718444081d1f90141b30be",
            ),
        ] {
            let bytes: Vec<u8> = (0..n).map(|i| (i % 251) as u8).collect();
            let mut incremental = super::Hasher::new();
            for chunk in bytes.chunks(37) {
                incremental.update(chunk);
            }
            assert_eq!(incremental.finish(), super::digest(&bytes));
            let actual: String = super::digest(&bytes)
                .iter()
                .map(|x| format!("{x:02x}"))
                .collect();
            assert_eq!(actual, expected);
        }
    }
}
