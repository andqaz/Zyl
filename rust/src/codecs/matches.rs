//! Поиск совпадений для DEFLATE и LZMA в ограниченном скользящем окне.
//! Кольцевая цепочка хранит позиции, не копируя исходные байты.
// WIDE использует четыре байта для цепочки кандидатов и хранит
// последнее трёхбайтовое совпадение отдельно. LZMA оставляет старую схему.
pub(super) struct Finder<const WIDE: bool = false> {
    heads: Vec<u32>,
    short: Vec<u16>,
    prev: Vec<u32>,
    depth: usize,
    shift: u32,
    lookahead: Option<(usize, (usize, usize))>,
}
impl<const WIDE: bool> Finder<WIDE> {
    /// Индекс последней позиции без цепочек для быстрого DEFLATE.
    pub(super) fn direct(size: usize) -> Self {
        // В прямом поиске цепочки нет. Больше корзин уменьшает вытеснение
        // дальних совпадений в коде, не меняя предел дистанции DEFLATE.
        let bits = size.next_power_of_two().ilog2().clamp(10, 17);
        Self {
            heads: vec![u32::MAX; 1 << bits],
            short: Vec::new(),
            prev: Vec::new(),
            depth: 1,
            shift: 32 - bits,
            lookahead: None,
        }
    }

    /// Проверяет резервный индекс троек только после промаха основного.
    /// Младшие биты позиции могут обернуться, поэтому сверяем сами байты.
    #[inline(always)]
    pub(super) fn machine_match(&mut self, src: &[u8], pos: usize, max: usize) -> (usize, usize) {
        let hit = self.direct_match(src, pos, max);
        if hit.0 != 0 || max < 3 {
            return hit;
        }
        let key = Self::hash3(src, pos, 19);
        let prev = std::mem::replace(&mut self.short[key], pos as u16);
        let distance = (pos as u16).wrapping_sub(prev) as usize;
        // Дальние тройки часто стоят дороже трёх литералов.
        if (1..=4096).contains(&distance)
            && distance <= pos
            && src[pos - distance..pos - distance + 3] == src[pos..pos + 3]
        {
            return (3, distance);
        }
        hit
    }

    /// Выделяет небольшой индекс только на первом подходящем блоке.
    pub(super) fn prepare_machine(&mut self) {
        if self.short.is_empty() {
            self.short.resize(1 << 13, 0);
        }
    }

    /// Проверяет одну ссылку в окне RFC 1951. Коллизия хеша даёт литерал.
    #[inline(always)]
    pub(super) fn direct_match(&mut self, src: &[u8], pos: usize, max: usize) -> (usize, usize) {
        if WIDE && max >= 8 {
            // Ключ и первые восемь байт сравнения берём одной загрузкой.
            // Для коротких ссылок длина известна без второго чтения хвоста.
            let prefix = u64::from_le_bytes(src[pos..pos + 8].try_into().unwrap());
            let key = (prefix as u32).wrapping_mul(0x9e3779b1) >> self.shift;
            let at = std::mem::replace(&mut self.heads[key as usize], pos as u32) as usize;
            // Весь словарь относится к одной порции DEFLATE. Расширяем до
            // вычитания, чтобы маркер пустой корзины u32::MAX даже на x86
            // не превратился в допустимое расстояние при переполнении.
            let distance = (pos as u64).wrapping_sub(at as u64);
            if distance.wrapping_sub(1) >= 32768 {
                return (0, 0);
            }
            let delta = prefix ^ u64::from_le_bytes(src[at..at + 8].try_into().unwrap());
            if delta as u32 != 0 {
                return (0, 0);
            }
            let len = if delta == 0 {
                8 + common(src, pos + 8, at + 8, max - 8)
            } else {
                delta.trailing_zeros() as usize / 8
            };
            return (len, distance as usize);
        }
        if max < 4 {
            return (0, 0);
        }
        let key = self.key(src, pos);
        let at = std::mem::replace(&mut self.heads[key], pos as u32) as usize;
        if at >= pos || pos - at > 32768 || src[at..at + 4] != src[pos..pos + 4] {
            return (0, 0);
        }
        (4 + common(src, pos + 4, at + 4, max - 4), pos - at)
    }

    /// Индексирует конец ссылки для поиска повторов через её границу.
    #[inline(always)]
    pub(super) fn direct_range(&mut self, src: &[u8], start: usize, end: usize) {
        // Пять перекрывающихся ключей в конце ссылки помещаются в одно
        // слово. Обновляем по порядку, чтобы при коллизии победил последний.
        if WIDE && end - start == 5 && start + 8 <= src.len() {
            let word = u64::from_le_bytes(src[start..start + 8].try_into().unwrap());
            for j in 0..5 {
                let key = ((word >> (j * 8)) as u32).wrapping_mul(0x9e3779b1) >> self.shift;
                self.heads[key as usize] = (start + j) as u32;
            }
            return;
        }
        let stop = end.min(src.len().saturating_sub(3));
        for i in start..stop {
            let key = self.key(src, i);
            self.heads[key] = i as u32;
        }
    }
    pub fn new(size: usize, window: usize, level: u32) -> Self {
        let bits = size
            .next_power_of_two()
            .ilog2()
            .clamp(10, if window <= 32768 { 15 } else { 18 });
        let depth = [1, 1, 2, 4, 8, 64, 80, 96, 128, 256][level as usize];
        Self {
            short: if WIDE {
                vec![u16::MAX; 32768]
            } else {
                Vec::new()
            },
            heads: vec![u32::MAX; 1 << bits],
            prev: vec![u32::MAX; size.next_power_of_two().min(window)],
            depth: if WIDE { 16 } else { depth },
            shift: 32 - bits,
            lookahead: None,
        }
    }
    #[inline]
    pub fn put(&mut self, src: &[u8], pos: usize) -> usize {
        if pos + 3 > src.len() {
            return usize::MAX;
        }
        let key = self.key(src, pos);
        if WIDE {
            self.short[Self::short_key(src, pos)] = pos as u16;
        }
        let old = std::mem::replace(&mut self.heads[key], pos as u32);
        let mask = self.prev.len() - 1;
        self.prev[pos & mask] = old;
        old as usize
    }
    // Оба индекса строятся из одного чтения. До замены возвращаем
    // старые позиции для поиска, включая короткую ссылку после оборота u16.
    #[inline(always)]
    fn index_word(&mut self, word: u32, pos: usize) -> (usize, usize) {
        let hash = (word & 0xffffff).wrapping_mul(0x9e3779b1);
        let old = std::mem::replace(&mut self.short[(hash >> 17) as usize], pos as u16);
        let delta = (pos as u16).wrapping_sub(old);
        let prev = pos.wrapping_sub(usize::from(delta));
        let key = word.wrapping_mul(0x9e3779b1);
        let old = std::mem::replace(&mut self.heads[(key >> self.shift) as usize], pos as u32);
        let mask = self.prev.len() - 1;
        self.prev[pos & mask] = old;
        (prev, old as usize)
    }
    /// Индексирует пропущенные байты совпадения или несжатого блока.
    /// Последнюю неполную группу обрабатываем по обычным правилам словаря.
    #[inline]
    pub fn insert_range(&mut self, src: &[u8], mut start: usize, end: usize) {
        if WIDE {
            let stop = end.min(src.len().saturating_sub(3));
            while start < stop {
                let word = u32::from_le_bytes(src[start..start + 4].try_into().unwrap());
                self.index_word(word, start);
                start += 1;
            }
        }
        for p in start..end {
            self.put(src, p);
        }
    }
    /// Вставляет позиции длинной ссылки LZMA. В одноцветной серии все
    /// тройки ведут в одну корзину, поэтому цепочка последовательна.
    #[inline]
    pub(super) fn insert_match(&mut self, src: &[u8], start: usize, end: usize) {
        if !WIDE
            && end >= start + 64
            && src[start..start + 8] == [src[start]; 8]
            && src[start..end - 1] == src[start + 1..end]
        {
            // Последние две тройки могут выходить за пределы серии.
            let stop = end - 2;
            let key = self.key(src, start);
            let old = std::mem::replace(&mut self.heads[key], (stop - 1) as u32);
            let mask = self.prev.len() - 1;
            self.prev[start & mask] = old;
            let mut i = start + 1;
            while i < stop {
                let first = i & mask;
                let n = (stop - i).min(self.prev.len() - first);
                for (k, link) in self.prev[first..first + n].iter_mut().enumerate() {
                    *link = (i + k - 1) as u32;
                }
                i += n;
            }
            self.insert_range(src, stop, end);
        } else {
            self.insert_range(src, start, end);
        }
    }
    #[inline]
    fn key(&self, src: &[u8], pos: usize) -> usize {
        if WIDE {
            if pos + 4 > src.len() {
                return 0;
            }
            return (u32::from_le_bytes(src[pos..pos + 4].try_into().unwrap())
                .wrapping_mul(0x9e3779b1)
                >> self.shift) as usize;
        }
        Self::hash3(src, pos, self.shift)
    }
    fn short_key(src: &[u8], pos: usize) -> usize {
        Self::hash3(src, pos, 17)
    }
    fn hash3(src: &[u8], pos: usize, shift: u32) -> usize {
        // Прочитанный до тройки байт отбрасываем. Так одна загрузка
        // собирает ключ и не требует чтения за концом входного блока.
        let word = if pos != 0 {
            u32::from_le_bytes(src[pos - 1..pos + 3].try_into().unwrap()) >> 8
        } else {
            u32::from_le_bytes([src[0], src[1], src[2], 0])
        };
        (word.wrapping_mul(0x9e3779b1) >> shift) as usize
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
        if self.prev.is_empty() {
            return at < pos && pos - at <= 32768 && src[at..at + 6] == src[pos..pos + 6];
        }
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
    #[inline(always)]
    pub fn find(&mut self, src: &[u8], pos: usize, max: usize) -> (usize, usize) {
        let (prev, at) = if pos + 4 <= src.len() && WIDE {
            self.index_word(
                u32::from_le_bytes(src[pos..pos + 4].try_into().unwrap()),
                pos,
            )
        } else {
            let prev = if WIDE && pos + 3 <= src.len() {
                let delta = (pos as u16).wrapping_sub(self.short[Self::short_key(src, pos)]);
                pos.wrapping_sub(usize::from(delta))
            } else {
                usize::MAX
            };
            (prev, self.put(src, pos))
        };
        let mut best = match self.lookahead.take() {
            Some((index, found)) if index == pos => found,
            _ => self.search(src, pos, max, at, if WIDE { 3 } else { 2 }),
        };
        if best.0 == 0
            && max >= 3
            && prev < pos
            && pos - prev <= 16384
            && src[prev..prev + 3] == src[pos..pos + 3]
        {
            best = (3, pos - prev);
        }
        // Пропускаем короткое совпадение, когда следующий байт открывает
        // более длинную цепочку без дополнительной цены за расстояние.
        if self.depth >= 8 && (3..=32).contains(&best.0) && best.0 < max && pos + 4 <= src.len() {
            let at = self.heads[self.key(src, pos + 1)] as usize;
            // При большой дистанции учитываем и равную длину. Сокращение
            // расстояния в 16 раз обычно экономит четыре дополнительных бита.
            let consider_tie = WIDE && best.1 >= 128 && best.0 > 3;
            let next = self.search(
                src,
                pos + 1,
                max - 1,
                at,
                best.0 - usize::from(consider_tie),
            );
            let closer = consider_tie && next.0 == best.0 && next.1 * 16 < best.1;
            if closer || next.0 > best.0 + usize::from(next.1 > best.1 * if WIDE { 4 } else { 8 }) {
                // При достижении границы просмотра длина может увеличиться
                // на следующем шаге. Только завершённый поиск можно повторно использовать.
                if WIDE && next.0 < max - 1 {
                    self.lookahead = Some((pos + 1, next));
                }
                return (0, 0);
            }
        }
        best
    }
    #[inline(always)]
    fn search(
        &self,
        src: &[u8],
        pos: usize,
        max: usize,
        mut at: usize,
        minimum: usize,
    ) -> (usize, usize) {
        let mut best = (minimum, 0);
        let cap = max.min(src.len() - pos);
        if cap <= minimum {
            return (0, 0);
        }
        // На широком индексе при достаточном остатке блока проверяем
        // восемь байт за одно сравнение, иначе оставляем короткий фильтр.
        if WIDE && minimum >= 3 && cap >= 8 {
            return self.word_search(src, pos, cap, at, minimum);
        }
        for _ in 0..self.depth {
            if at >= pos || pos - at > self.prev.len() {
                break;
            }
            let suffix_matches = if best.0 >= 3 {
                let offset = best.0 - 3;
                src[at + offset..at + offset + 4] == src[pos + offset..pos + offset + 4]
            } else {
                src[at + 2] == src[pos + 2]
            };
            if suffix_matches {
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

    #[inline(always)]
    fn word_search(
        &self,
        src: &[u8],
        pos: usize,
        cap: usize,
        mut at: usize,
        minimum: usize,
    ) -> (usize, usize) {
        let mut best = (minimum, 0);
        let prefix = u64::from_le_bytes(src[pos..pos + 8].try_into().unwrap());
        // Чтобы улучшить результат, кандидат должен совпадать в том числе
        // на первом байте за текущей границей. Проверяем его вместе с тремя
        // предыдущими, до чтения префикса и подсчёта длины.
        let suffix = |start: usize, len: usize| {
            u32::from_le_bytes(src[start + len - 3..=start + len].try_into().unwrap())
        };
        let mut check = suffix(pos, minimum);
        for _ in 0..self.depth {
            if at >= pos || pos - at > self.prev.len() {
                break;
            }
            let next = self.prev[at & (self.prev.len() - 1)] as usize;
            if suffix(at, best.0) != check {
                if next >= at {
                    break;
                }
                at = next;
                continue;
            }
            let delta = u64::from_le_bytes(src[at..at + 8].try_into().unwrap()) ^ prefix;
            let n = if delta != 0 {
                (delta.trailing_zeros() >> 3) as usize
            } else {
                8 + common(src, pos + 8, at + 8, cap - 8)
            };
            if n > best.0 {
                best = (n, pos - at);
                if n == cap {
                    break;
                }
                check = suffix(pos, n);
            }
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
    // Короткие совпадения и коллизии не должны оплачивать диспетчеризацию.
    if max >= 72 {
        let a = u64::from_le_bytes(data[p..p + 8].try_into().unwrap());
        let b = u64::from_le_bytes(data[q..q + 8].try_into().unwrap());
        if a != b {
            return (a ^ b).trailing_zeros() as usize / 8;
        }
        n = 8 + super::byte_scan::prefix(&data[p + 8..p + max], &data[q + 8..q + max]);
    }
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
pub(super) fn span<const WIDE: bool>(
    data: &[u8],
    pos: usize,
    max: usize,
    find: &Finder<WIDE>,
) -> (usize, bool) {
    let limit = data.len().min(pos + max);
    let mut end = pos;
    let mut store = false;
    let mut samples = [usize::MAX; 512];
    while end + 256 <= limit {
        // В 20 одинаковых байтах уже 190 пар. При таком префиксе
        // основной цикл заведомо не меняет таблицу проб словаря.
        if data[end..end + 20] == [data[end]; 20] {
            if store {
                return (end, true);
            }
            end += 256;
            continue;
        }
        const RANDOM_PAIR_LIMIT: u32 = 166;
        let mut counts = [0u8; 256];
        let mut pairs = 0u32;
        // Число пар только растёт. Проверяем порог группами, чтобы не
        // ветвиться на каждом байте. До порога один символ встречается
        // максимум 18 раз, так что ещё 16 байтов помещаются в счётчик u8.
        for group in data[end..end + 256].as_chunks::<16>().0 {
            for &b in group {
                let n = &mut counts[b as usize];
                pairs += u32::from(*n);
                *n += 1;
            }
            if pairs >= RANDOM_PAIR_LIMIT {
                break;
            }
        }
        let random = pairs < RANDOM_PAIR_LIMIT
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

#[cfg(test)]
mod range_tests {
    use super::Finder;

    #[test]
    fn machine_triples_respect_distance_and_window_wrap() {
        for distance in [4, 4096, 4097, 65540] {
            let mut data = vec![0; distance + 8];
            data[..4].copy_from_slice(b"abc0");
            data[distance..distance + 4].copy_from_slice(b"abc1");
            let mut f = Finder::<true>::direct(data.len());
            f.prepare_machine();
            assert_eq!(f.machine_match(&data, 0, 8), (0, 0));
            let hit = f.machine_match(&data, distance, 8);
            assert_eq!(
                hit,
                if distance <= 4096 {
                    (3, distance)
                } else {
                    (0, 0)
                }
            );
        }
    }

    #[test]
    fn uniform_chain_matches_scalar_including_wrap() {
        for start in [1, 4000, 4095, 8191] {
            for n in [63, 64, 65, 272] {
                let end = start + n;
                let mut src = vec![42; end + 2];
                src[end..].copy_from_slice(&[3, 5]);
                let mut plain = Finder::<false>::new(src.len(), 4096, 5);
                let mut fast = Finder::<false>::new(src.len(), 4096, 5);
                for i in 0..end {
                    plain.put(&src, i);
                }
                for i in 0..start {
                    fast.put(&src, i);
                }
                fast.insert_match(&src, start, end);
                assert_eq!(fast.heads, plain.heads);
                assert_eq!(fast.prev, plain.prev);
            }
        }
    }

    #[test]
    fn five_keys_match_scalar_inserts_at_end_of_chunk() {
        let data = b"abcabcabcabcabcabc";
        for start in 0..=data.len() - 5 {
            let mut batch = Finder::<true>::direct(data.len());
            let mut scalar = Finder::<true>::direct(data.len());
            batch.direct_range(data, start, start + 5);
            for i in start..start + 5 {
                scalar.direct_range(data, i, i + 1);
            }
            assert_eq!(batch.heads, scalar.heads);
        }
    }

    #[test]
    fn direct_distance_includes_last_byte_of_window() {
        let data = vec![42; 32769 + 16];
        for distance in [1, 32767, 32768, 32769] {
            let mut finder = Finder::<true>::direct(data.len());
            assert_eq!(finder.direct_match(&data, 0, 16), (0, 0));
            let expected = if distance <= 32768 {
                (16, distance)
            } else {
                (0, 0)
            };
            assert_eq!(finder.direct_match(&data, distance, 16), expected);
            assert_eq!(finder.direct_match(&data, distance, 16), (0, 0));
        }
    }

    #[test]
    fn direct_match_respects_prefix_and_limit() {
        for len in 3..=12 {
            let mut data = *b"abcdefghijklabcdefghijkl";
            if len < 12 {
                data[12 + len] ^= 1;
            }
            for limit in 3..=12 {
                let mut finder = Finder::<true>::direct(data.len());
                finder.direct_match(&data, 0, 12);
                let found = finder.direct_match(&data, 12, limit);
                let expected = len.min(limit);
                assert_eq!(found, if expected < 4 { (0, 0) } else { (expected, 12) });
            }
        }
    }

    #[test]
    fn pair_threshold_preserves_store_decision() {
        let finder = Finder::<true>::direct(256);
        let mut data = std::array::from_fn::<_, 256, _>(|i| i as u8);
        // 153 + 10 + 1 + 1 пар. Последняя замена даёт ровно 166.
        data[..18].fill(0);
        data[18..23].fill(18);
        data[24] = 23;
        data[26] = 25;
        assert_eq!(super::span(&data, 0, 256, &finder), (256, true));
        data[28] = 27;
        assert_eq!(super::span(&data, 0, 256, &finder), (256, false));
        assert_eq!(super::span(&[0; 256], 0, 256, &finder), (256, false));
    }

    // Независимый эталон перебирает ту же цепочку без фильтрации
    // по началу и концу совпадения, включая границу кольцевого окна.
    #[test]
    fn wide_search_matches_bytewise_candidates() {
        let mut data = Vec::new();
        for i in 0..2200u32 {
            data.extend_from_slice(b"shared-prefix-123456789");
            data.extend_from_slice(&(i % 41).to_le_bytes());
            data.extend_from_slice(&i.to_le_bytes());
        }
        let mut finder = Finder::<true>::new(data.len(), 32768, 5);
        for pos in 0..data.len() {
            let at = finder.put(&data, pos);
            if pos % 17 != 0 && pos + 258 < data.len() {
                continue;
            }
            for (max, min) in [(4, 3), (7, 3), (8, 3), (9, 8), (33, 7), (258, 3), (258, 26)] {
                let mut expected = (min, 0);
                let mut candidate = at;
                let cap = max.min(data.len() - pos);
                for _ in 0..finder.depth {
                    if candidate >= pos || pos - candidate > 32768 {
                        break;
                    }
                    let n = (0..cap)
                        .take_while(|&k| data[pos + k] == data[candidate + k])
                        .count();
                    if n > expected.0 {
                        expected = (n, pos - candidate);
                    }
                    let next = finder.prev[candidate & 32767] as usize;
                    if next >= candidate {
                        break;
                    }
                    candidate = next;
                }
                if expected.1 == 0 {
                    expected = (0, 0);
                }
                assert_eq!(
                    finder.search(&data, pos, max, at, min),
                    expected,
                    "{pos}/{max}/{min}"
                );
            }
        }
    }

    fn compare<const WIDE: bool>() {
        let data: Vec<_> = (0..140_003usize)
            .map(|i| (i.wrapping_mul(7919) ^ (i >> 5)) as u8)
            .collect();
        let mut one = Finder::<WIDE>::new(data.len(), 32768, 5);
        let mut many = Finder::<WIDE>::new(data.len(), 32768, 5);
        let mut start = 0;
        for end in [0, 1, 7, 16, 32768, 65536, 65537, 131073, data.len()] {
            many.insert_range(&data, start, end);
            for pos in start..end {
                one.put(&data, pos);
            }
            assert_eq!(many.heads, one.heads);
            assert_eq!(many.prev, one.prev);
            assert_eq!(many.short, one.short);
            start = end;
        }
    }
    #[test]
    fn ranges_match_single_inserts_across_window_wrap() {
        compare::<false>();
        compare::<true>();
    }
}
