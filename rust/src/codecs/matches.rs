//! Поиск совпадений для DEFLATE и LZMA в ограниченном скользящем окне.
//! Кольцевая цепочка хранит позиции, не копируя исходные байты.
pub(super) struct Finder {
    heads: Vec<u32>,
    prev: Vec<u32>,
    depth: usize,
    shift: u32,
}
impl Finder {
    pub fn new(size: usize, window: usize, level: u32) -> Self {
        let bits = size
            .next_power_of_two()
            .ilog2()
            .clamp(10, if window <= 32768 { 15 } else { 18 });
        let depth = [1, 1, 2, 4, 8, 64, 80, 96, 128, 256][level as usize];
        Self {
            heads: vec![u32::MAX; 1 << bits],
            prev: vec![u32::MAX; size.next_power_of_two().min(window)],
            depth,
            shift: 32 - bits,
        }
    }
    #[inline]
    pub fn put(&mut self, src: &[u8], pos: usize) -> usize {
        if pos + 3 > src.len() {
            return usize::MAX;
        }
        let key = self.key(src, pos);
        let old = std::mem::replace(&mut self.heads[key], pos as u32);
        let mask = self.prev.len() - 1;
        self.prev[pos & mask] = old;
        old as usize
    }
    #[inline]
    fn key(&self, src: &[u8], pos: usize) -> usize {
        ((u32::from(src[pos]) | u32::from(src[pos + 1]) << 8 | u32::from(src[pos + 2]) << 16)
            .wrapping_mul(0x9e3779b1)
            >> self.shift) as usize
    }
    /// Сдвиг кратен размеру кольца. Устаревшие позиции уходят за диапазон
    /// допустимых смещений ввода и отбрасываются при поиске.
    pub fn slide(&mut self, shift: usize) {
        for table in [&mut self.heads, &mut self.prev] {
            for link in table {
                *link = link.wrapping_sub(shift as u32);
            }
        }
    }
    fn repeats(&self, src: &[u8], pos: usize) -> bool {
        let mut at = self.heads[self.key(src, pos)] as usize;
        for _ in 0..4 {
            if at >= pos || pos - at > self.prev.len() {
                break;
            }
            if src[at..at + 6] == src[pos..pos + 6] {
                return true;
            }
            at = self.prev[at & (self.prev.len() - 1)] as usize;
        }
        false
    }
    pub fn find(&mut self, src: &[u8], pos: usize, max: usize) -> (usize, usize) {
        let at = self.put(src, pos);
        let best = self.search(src, pos, max, at);
        // Пропускаем короткое совпадение, когда следующий байт открывает
        // более длинную цепочку без дополнительной цены за расстояние.
        if self.depth >= 8 && (3..=32).contains(&best.0) && best.0 < max && pos + 4 <= src.len() {
            let at = self.heads[self.key(src, pos + 1)] as usize;
            let next = self.search(src, pos + 1, max - 1, at);
            if next.0 > best.0 + usize::from(next.1 > best.1 * 8) {
                return (0, 0);
            }
        }
        best
    }
    fn search(&self, src: &[u8], pos: usize, max: usize, mut at: usize) -> (usize, usize) {
        let mut best = (2, 0);
        let cap = max.min(src.len() - pos);
        if cap < 3 {
            return (0, 0);
        }
        for _ in 0..self.depth {
            if at >= pos || pos - at > self.prev.len() {
                break;
            }
            if src[at + best.0] == src[pos + best.0] {
                let n = common(src, pos, at, cap);
                if n > best.0 {
                    best = (n, pos - at);
                    if n == cap {
                        break;
                    }
                }
            }
            let next = self.prev[at & (self.prev.len() - 1)] as usize;
            if next >= at {
                break;
            }
            at = next;
        }
        if best.1 == 0 { (0, 0) } else { best }
    }
}
#[inline]
pub(super) fn common(data: &[u8], p: usize, q: usize, max: usize) -> usize {
    let mut n = 0;
    while n + 8 <= max {
        let a = u64::from_le_bytes(data[p + n..p + n + 8].try_into().unwrap());
        let b = u64::from_le_bytes(data[q + n..q + n + 8].try_into().unwrap());
        if a != b {
            return n + (a ^ b).trailing_zeros() as usize / 8;
        }
        n += 8;
    }
    while n < max && data[p + n] == data[q + n] {
        n += 1
    }
    n
}

/// Отделяет участки с равномерным распределением байтов от текста.
/// Перед прямой записью проверяем выборку на повторы в предыдущем словаре.
pub(super) fn span(data: &[u8], pos: usize, max: usize, find: &Finder) -> (usize, bool) {
    let limit = data.len().min(pos + max);
    let mut end = pos;
    let mut store = false;
    let mut samples = [usize::MAX; 512];
    while end + 256 <= limit {
        let mut counts = [0u16; 256];
        let mut pairs = 0u32;
        for &b in &data[end..end + 256] {
            let n = &mut counts[b as usize];
            pairs += u32::from(*n);
            *n += 1;
        }
        let random = pairs < 166
            && !(end..end + 250).step_by(32).any(|i| {
                let key = (u16::from_le_bytes([data[i], data[i + 1]]) as usize) & 511;
                let last = std::mem::replace(&mut samples[key], i);
                (last < i && data[last..last + 6] == data[i..i + 6]) || find.repeats(data, i)
            });
        if end == pos {
            store = random
        } else if random != store {
            return (end, store);
        }
        end += 256;
        if store && end - pos >= 32768 {
            return (end, store);
        }
    }
    if store && end != limit {
        return (end, true);
    }
    (limit, store)
}
