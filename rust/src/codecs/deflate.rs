//! Поток RFC 1951. Выбирает минимальное из трёх представлений блока
//! по реальным битовым затратам, включая описание динамических деревьев.
use super::matches::Finder;

pub(super) const LENGTH: [usize; 29] = [
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131,
    163, 195, 227, 258,
];
pub(super) const LBITS: [usize; 29] = [
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0,
];
pub(super) const DISTANCE: [usize; 30] = [
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537,
    2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577,
];
pub(super) const DBITS: [usize; 30] = [
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13,
    13,
];
pub(super) const ORDER: [usize; 19] = [
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15,
];
pub(super) fn fixed() -> [u8; 288] {
    let mut v = [8; 288];
    v[144..256].fill(9);
    v[256..280].fill(7);
    v
}
#[derive(Default)]
struct Writer {
    // Первая граница Stored снимает зависимость остальных блоков от входного сдвига.
    first_alignment: Option<usize>,
    alignment_sensitive: bool,
    bytes: Vec<u8>,
    pending: usize,
    count: usize,
}
impl Writer {
    #[inline(always)]
    fn put(&mut self, value: usize, n: usize) {
        self.pending |= value << self.count;
        self.count += n;
        // За один вызов добавляется не более 48 бит. В свободное место
        // пишем целое слово, оставляя видимыми только завершённые байты.
        #[cfg(target_pointer_width = "64")]
        if self.bytes.capacity() - self.bytes.len() >= 8 {
            let size = self.bytes.len();
            let bytes = self.count / 8;
            self.bytes.extend_from_slice(&self.pending.to_le_bytes());
            self.bytes.truncate(size + bytes);
            self.pending >>= bytes * 8;
            self.count &= 7;
            return;
        }
        while self.count >= 8 {
            self.bytes.push(self.pending as u8);
            self.pending >>= 8;
            self.count -= 8;
        }
    }
    fn align_stored(&mut self) {
        self.first_alignment
            .get_or_insert(self.bytes.len() * 8 + self.count);
        self.align();
    }
    fn align(&mut self) {
        self.put(0, (8 - self.count) & 7)
    }
}
fn lengths(freq: &[usize], max: u8) -> Vec<u8> {
    // Алфавит Deflate содержит до 286 листьев. Для номеров листьев
    // и всех внутренних узлов достаточно десяти младших битов.
    const SYMBOL_BITS: usize = 10;
    const SYMBOL_MASK: usize = (1 << SYMBOL_BITS) - 1;
    let mut counts = freq.to_vec();
    loop {
        // Листья упорядочены по весу и номеру. Суммы двух минимальных
        // весов не убывают, поэтому для внутренних узлов достаточно FIFO.
        let mut queue = Vec::with_capacity(2 * counts.len());
        for (i, &weight) in counts.iter().enumerate() {
            if weight != 0 {
                queue.push((weight << SYMBOL_BITS) | i);
            }
        }
        if queue.is_empty() {
            queue.push(1 << SYMBOL_BITS);
        }
        if queue.len() == 1 {
            queue.push((1 << SYMBOL_BITS) | usize::from(queue[0] & SYMBOL_MASK == 0));
        }
        queue.sort_unstable();
        let leaves = queue.len();
        let mut leaf = 0;
        let mut branch = leaves;
        let mut nodes = Vec::with_capacity(leaves - 1);
        for _ in 1..leaves {
            let mut take = || {
                if leaf < leaves && (branch == queue.len() || queue[leaf] < queue[branch]) {
                    leaf += 1;
                    queue[leaf - 1]
                } else {
                    branch += 1;
                    queue[branch - 1]
                }
            };
            let a = take();
            let b = take();
            let weight = (a >> SYMBOL_BITS) + (b >> SYMBOL_BITS);
            queue.push((weight << SYMBOL_BITS) | (freq.len() + nodes.len()));
            nodes.push((a & SYMBOL_MASK, b & SYMBOL_MASK));
        }
        let mut lens = vec![0u8; freq.len() + nodes.len()];
        for (idx, &(i, j)) in nodes.iter().enumerate().rev() {
            let n = lens[freq.len() + idx] + 1;
            lens[i] = n;
            lens[j] = n
        }
        lens.truncate(freq.len());
        if lens.iter().all(|&l| l <= max) {
            return lens;
        }
        for n in &mut counts {
            *n = n.div_ceil(2)
        }
    }
}
// Символ и длина читаются вместе. Алфавиты RFC 1951 ограничены,
// поэтому три таблицы помещаются на стеке без выделений на каждый блок.
#[derive(Clone, Copy, Default)]
struct Code {
    bits: u16,
    len: u16,
}

fn codes<const N: usize>(lens: &[u8]) -> [Code; N] {
    let mut next = [0; 16];
    for &len in lens {
        if len != 0 {
            next[len as usize] += 1usize
        }
    }
    let mut start = 0;
    for n in &mut next {
        let count = *n;
        *n = start;
        start = (start + count) << 1
    }
    let mut table = [Code::default(); N];
    for (code, &len) in table[..lens.len()].iter_mut().zip(lens) {
        if len != 0 {
            let n = &mut next[len as usize];
            code.bits = (*n as u16).reverse_bits() >> (16 - len);
            code.len = u16::from(len);
            *n += 1;
        }
    }
    table
}
fn header(out: &mut Writer, lit: &[u8], dist: &[u8]) {
    let mut runs = Vec::new();
    let all = [lit, dist].concat();
    let mut i = 0;
    while i < all.len() {
        let symbol = all[i] as usize;
        let mut n = all[i..]
            .iter()
            .take_while(|&&x| x as usize == symbol)
            .count();
        i += n;
        if symbol == 0 {
            while n >= 11 {
                let len = n.min(138);
                runs.push((18, len - 11, 7));
                n -= len
            }
            if n >= 3 {
                runs.push((17, n - 3, 3));
                n = 0
            }
        } else {
            runs.push((symbol, 0, 0));
            n -= 1;
            while n >= 3 {
                let len = n.min(6);
                runs.push((16, len - 3, 2));
                n -= len
            }
        }
        for _ in 0..n {
            runs.push((symbol, 0, 0))
        }
    }
    let mut freq = [0; 19];
    for &(id, _, _) in &runs {
        freq[id] += 1
    }
    let lens = lengths(&freq, 7);
    let bits = codes::<19>(&lens);
    let m = ORDER.iter().rposition(|&i| lens[i] != 0).unwrap().max(3) + 1;
    out.put(lit.len() - 257, 5);
    out.put(dist.len() - 1, 5);
    out.put(m - 4, 4);
    for &i in &ORDER[..m] {
        out.put(lens[i] as usize, 3)
    }
    for (id, x, n) in runs {
        out.put(bits[id].bits as usize, bits[id].len as usize);
        out.put(x, n)
    }
}
fn cost(lens: &[u8], freq: &[usize]) -> usize {
    lens.iter().zip(freq).map(|(&l, &n)| l as usize * n).sum()
}
fn block<const WIDE: bool, const DIRECT: bool, const SHORT: bool>(
    out: &mut Writer,
    data: &[u8],
    start: usize,
    mut end: usize,
    find: &mut Finder<WIDE>,
    seq: &mut Vec<u32>,
    last: bool,
) -> usize {
    let mut freq = [0; 286];
    let mut offsets = [0; 30];
    seq.clear();
    let mut extras = 0;
    let mut pos = start;
    let mut period = None;
    let mut probed = false;
    while pos < end {
        let cap = 258.min(end - pos);
        let (len, d) = match period {
            Some(distance) => (cap, distance),
            None if SHORT => find.machine_match(data, pos, cap),
            None if DIRECT => find.direct_match(data, pos, cap),
            None => find.find(data, pos, cap),
        };
        if len < 3 || len == 3 && !WIDE && d > 4096 {
            let symbol = data[pos];
            freq[symbol as usize] += 1;
            seq.push(u32::from(symbol));
            pos += 1;
        } else {
            let i = LEN_SLOT[len] as usize;
            let j = DIST_SLOT[d] as usize;
            freq[257 + i] += 1;
            offsets[j] += 1;
            extras += LBITS[i] + DBITS[j];
            // 9 бит на символ, 5 на код дистанции и ещё 5+13 на добавочные поля.
            // Без выравнивания между полями одна пара занимает ровно четыре байта.
            seq.push(
                ((257 + i) | (j << 9) | ((len - LENGTH[i]) << 14) | ((d - DISTANCE[j]) << 19))
                    as u32,
            );
            // Для повторяющегося хвоста сравниваем все оставшиеся байты один раз.
            // Словарь после него больше не нужен. Одна попытка на блок ограничивает
            // работу на данных с длинными, но не полными совпадениями.
            if !probed && len == 258 && data.len() - pos >= 2048 {
                probed = true;
                if data[pos..] == data[pos - d..data.len() - d] {
                    period = Some(d);
                    end = data.len();
                    // Все полные ссылки хвоста имеют тот же код. Статистику
                    // Хаффмана считаем за раз, остаток обработает обычный цикл.
                    let extra = (end - pos) / len - 1;
                    let token = seq[seq.len() - 1];
                    seq.reserve_exact(extra + 4);
                    seq.resize(seq.len() + extra, token);
                    freq[257 + i] += extra;
                    offsets[j] += extra;
                    extras += extra * (LBITS[i] + DBITS[j]);
                    pos += extra * len;
                }
            }
            if period.is_none() {
                if DIRECT {
                    // Восемь байт дают пять ключей, включая два перед
                    // границей ссылки. При короткой ссылке повторная запись
                    // уже пройденной позиции сохраняет порядок ключей.
                    let next = pos + len;
                    find.direct_range(data, next.saturating_sub(5), next);
                } else {
                    find.insert_range(data, pos + 1, pos + len);
                }
            }
            pos += len;
        }
    }
    freq[256] = 1;
    seq.push(256);
    let mut lit = lengths(&freq, 15);
    let mut dist = lengths(&offsets, 15);
    while lit.last() == Some(&0) {
        lit.pop();
    }
    while dist.last() == Some(&0) {
        dist.pop();
    }
    let mut description = Writer::default();
    header(&mut description, &lit, &dist);
    let dynamic =
        description.bytes.len() * 8 + description.count + cost(&lit, &freq) + cost(&dist, &offsets);
    let fixed_cost = cost(&fixed(), &freq) + 5 * offsets.iter().sum::<usize>();
    out.put(usize::from(last && end == data.len()), 1);
    let coded = dynamic.min(fixed_cost) + extras;
    let stored = 32 + (end - start) * 8;
    if out.first_alignment.is_none() && (stored..stored + 7).contains(&coded) {
        out.alignment_sensitive = true;
    }
    if end - start <= u16::MAX as usize && coded >= stored + ((14 - out.count) & 7) {
        out.put(0, 2);
        out.align_stored();
        let n = (end - start) as u16;
        out.bytes.extend(n.to_le_bytes());
        out.bytes.extend((!n).to_le_bytes());
        out.bytes.extend_from_slice(&data[start..end]);
        return end;
    }
    // Стоимость блока уже известна. Оставляем запас для записи целого
    // машинного слова даже при неполном последнем байте.
    out.bytes.reserve(coded.div_ceil(8) + 9);
    if dynamic < fixed_cost {
        out.put(2, 2);
        for b in description.bytes {
            out.put(b as usize, 8)
        }
        out.put(description.pending, description.count);
    } else {
        out.put(1, 2);
        lit = fixed().to_vec();
        dist = vec![5; 32]
    }
    let a = codes::<288>(&lit);
    let b = codes::<32>(&dist);
    let mut tokens = seq.as_slice();
    while let Some((&token, remaining)) = tokens.split_first() {
        tokens = remaining;
        let s = (token & 511) as usize;
        let bits = a[s].bits as usize;
        let width = a[s].len as usize;
        if s <= 256 {
            // Три литерала занимают до 45 бит. Даже с остатком предыдущей
            // записи они помещаются в одно слово. Ссылки всегда больше 256.
            #[cfg(target_pointer_width = "64")]
            if let [next @ 0..=256, rest @ ..] = tokens {
                let t = a[*next as usize];
                let pair = bits | ((t.bits as usize) << width);
                let pair_len = width + t.len as usize;
                tokens = rest;
                if DIRECT && let [third @ 0..=256, tail @ ..] = rest {
                    let u = a[*third as usize];
                    out.put(
                        pair | ((u.bits as usize) << pair_len),
                        pair_len + u.len as usize,
                    );
                    tokens = tail;
                } else {
                    out.put(pair, pair_len);
                }
                continue;
            }
            out.put(bits, width);
        } else {
            let k = ((token >> 9) & 31) as usize;
            let x = (token >> 14) & 31;
            let y = token >> 19;
            let distance = width + LBITS[s - 257];
            let extra = distance + b[k].len as usize;
            // До 48 бит на пару и до семи бит в накопителе.
            #[cfg(target_pointer_width = "64")]
            out.put(
                bits | ((x as usize) << width)
                    | ((b[k].bits as usize) << distance)
                    | ((y as usize) << extra),
                extra + DBITS[k],
            );
            #[cfg(target_pointer_width = "32")]
            {
                out.put(bits | ((x as usize) << width), distance);
                out.put(b[k].bits as usize, extra - distance);
                out.put(y as usize, DBITS[k]);
            }
        }
    }
    end
}
fn append(out: &mut Writer, data: &[u8], level: u32, last: bool) {
    // При малом периоде вся полезная история помещается в короткое
    // окно. Сверяем полный хвост, одного совпадения префикса недостаточно.
    if level == 5 && data.len() >= 4096 && short_period(data) {
        let mut find = Finder::<false>::new(1024, 1024, level);
        block::<false, false, false>(out, data, 0, data.len(), &mut find, &mut Vec::new(), last);
        return;
    }
    // На коротких данных дополнительный индекс дороже поиска.
    if data.len() >= 4096 && (level == 1 || level == 5 && binary_prefix(data)) {
        encode_chunk::<true, true>(out, data, level, last)
    } else if level == 5 && data.len() > 32768 {
        encode_chunk::<true, false>(out, data, level, last)
    } else {
        encode_chunk::<false, false>(out, data, level, last)
    }
}

// Проверяем несколько областей, поскольку начало двоичной секции
// часто заполнено нулями. Проба не влияет на границы потока.
fn binary_prefix(data: &[u8]) -> bool {
    for start in [0, data.len() / 2, data.len() - 256] {
        if data[start..start + 256]
            .iter()
            .any(|&b| b < 9 || (14..32).contains(&b))
        {
            return true;
        }
    }
    false
}
fn short_period(data: &[u8]) -> bool {
    // При периоде до 96 байт любой участок в 256 байт проходит
    // проверку энтропии span как сжимаемый.
    (1..=96)
        .find(|&i| data[i..i + 8] == data[..8])
        .is_some_and(|i| data[i..] == data[..data.len() - i])
}

/// Оценивает долю троек, у которых меняется следующий байт.
/// Нули и длинные повторы не дают ложных голосов за короткий поиск.
fn prefers_triples(data: &[u8]) -> bool {
    const SAMPLE: usize = 512;
    if data.len() < SAMPLE {
        return false;
    }
    let mut last = [0u32; 512];
    let mut changes = 0;
    for bytes in data[..SAMPLE].windows(4) {
        let word = u32::from_le_bytes(bytes.try_into().unwrap());
        let key = ((word & 0xff_ffff).wrapping_mul(0x9e3779b1) >> 23) as usize;
        let previous = std::mem::replace(&mut last[key], word);
        let delta = previous ^ word;
        changes += usize::from(previous != 0 && delta != 0 && delta & 0xff_ffff == 0);
    }
    changes >= SAMPLE * 15 / 100
}

fn encode_chunk<const WIDE: bool, const DIRECT: bool>(
    out: &mut Writer,
    data: &[u8],
    level: u32,
    last: bool,
) {
    let mut find = if DIRECT {
        Finder::<WIDE>::direct(data.len())
    } else {
        Finder::<WIDE>::new(data.len(), 32768, level)
    };

    // Соседние блоки одной порции переиспользуют память списка символов.
    let mut seq = Vec::with_capacity(data.len().min(32768));
    let machine = DIRECT && level == 5 && data.len() >= 128 << 10 && data.starts_with(b"MZ");
    let mut pos = 0;
    loop {
        // В исполняемых файлах код, таблицы и ресурсы имеют разную
        // статистику. Обновляем дерево чаще, сохраняя историю словаря.
        let limit = if WIDE && !DIRECT { 32768 } else { 65535 };
        let (mut end, store) = if machine {
            // Блок 32 КиБ сохраняет историю соседней секции. Точный
            // выбор Stored, Fixed или Dynamic остаётся в block.
            ((pos + 32768).min(data.len()), false)
        } else {
            super::matches::span(data, pos, limit, &find)
        };
        // Для смешанных двоичных файлов короткие участки с разной
        // энтропией выгоднее обслуживать одним деревом Хаффмана.
        if !store && level == 5 && data.len() > 32768 && end - pos < 8192 && end < data.len() {
            end = (pos + 32768).min(data.len());
        }
        if store {
            out.put(usize::from(last && end == data.len()), 3);
            out.align_stored();
            let len = (end - pos) as u16;
            out.bytes.extend(len.to_le_bytes());
            out.bytes.extend((!len).to_le_bytes());
            out.bytes.extend_from_slice(&data[pos..end]);
            // Словарь нужен только следующему блоку этой порции.
            if end < data.len() {
                if DIRECT {
                    find.direct_range(data, pos, end);
                } else {
                    find.insert_range(data, pos, end);
                }
            }
        } else if machine && prefers_triples(&data[pos..end]) {
            find.prepare_machine();
            end = block::<WIDE, DIRECT, true>(out, data, pos, end, &mut find, &mut seq, last);
        } else {
            end = block::<WIDE, DIRECT, false>(out, data, pos, end, &mut find, &mut seq, last);
        }
        if end == data.len() {
            break;
        }
        pos = end
    }
}

use super::Compression;
use std::io::{self, Write};

/// Кодер ZIP и GZIP. Сохраняет неполный байт между порциями входа.
pub struct DeflateEncoder<W> {
    output: W,
    input: Vec<u8>,
    level: u32,
    bits: Writer,
}
#[path = "deflate_parallel.rs"]
mod parallel;
const STREAM_CHUNK: usize = 1 << 20;
impl DeflateEncoder<Vec<u8>> {
    /// На малых пулах обрабатывает большую запись ZIP порциями по числу
    /// работников. Принимает до 24 МиБ. Возвращает Deflate и CRC исходных байтов. При обрыве
    /// потока или отмене промежуточные блоки не передаются писателю.
    pub fn encode_bounded(
        mut input: impl io::Read,
        size: usize,
        level: Compression,
    ) -> io::Result<(Vec<u8>, u32)> {
        if level.level() == 0 || size == 0 || size > 24 << 20 {
            return Err(io::ErrorKind::InvalidInput.into());
        }
        let workers = rayon::current_num_threads().min(4);
        let mut buffer = vec![0; size.min(workers * STREAM_CHUNK)];
        let mut left = size;
        let mut crc = super::crc32::Hasher::new();
        let mut out = Writer::default();
        while left != 0 {
            crate::checkpoint()?;
            let n = left.min(buffer.len());
            let data = &mut buffer[..n];
            input.read_exact(data)?;
            crc.update(data);
            left -= n;
            if workers == 1 {
                append(&mut out, data, level.level(), left == 0);
            } else {
                parallel::append_batch(&mut out, data, level.level(), left == 0)?;
            }
        }
        out.align();
        Ok((out.bytes, crc.finalize()))
    }

    /// Сжимает запись ZIP и возвращает CRC-32 исходных байтов.
    /// На больших записях вычисление суммы не задерживает запуск сжатия.
    /// Ошибки кодирования и отмены передаются писателю ZIP.
    pub fn encode_zip_checked(data: &[u8], level: Compression) -> io::Result<(Vec<u8>, u32)> {
        let encode = || Self::encode_zip_slice(data, level);
        let checksum = || crate::crc32::hash(data);
        // На AArch64 аппаратный CRC32 уже чередует независимые цепочки.
        // На M1 Pro дополнительное задание конкурирует с частями DEFLATE.
        if !cfg!(target_arch = "aarch64")
            && data.len() > STREAM_CHUNK
            && rayon::current_num_threads() > 2
        {
            let (packed, crc) = rayon::join(encode, checksum);
            Ok((packed?, crc))
        } else {
            let crc = checksum();
            Ok((encode()?, crc))
        }
    }

    /// Готовит буфер ZIP с выбранным ускорителем. Возвращает ошибку при
    /// отмене или нулевом уровне. Формат потока остаётся raw DEFLATE.
    pub fn encode_zip_slice(data: &[u8], level: Compression) -> io::Result<Vec<u8>> {
        #[cfg(feature = "native-deflate")]
        if level.level() != 0
            && let Some(output) = crate::native_deflate::encode(data, level.level())
        {
            crate::checkpoint()?;
            return Ok(output);
        }
        #[cfg(feature = "native-deflate")]
        if level.level() == 5
            && (STREAM_CHUNK + 1..=8 << 20).contains(&data.len())
            && data.starts_with(b"MZ")
            && rayon::current_num_threads() > 1
            && crate::native_deflate::automatic()
            && let Some(output) = parallel::executable(data)?
        {
            return Ok(output);
        }
        Self::encode_slice(data, level)
    }

    /// Сжимает отдельную короткую запись ZIP без копии входа и выходного
    /// буфера. Для длинных потоков и уровня Store используется обычный Write.
    pub fn encode_slice(data: &[u8], level: Compression) -> io::Result<Vec<u8>> {
        if level.level() == 0 {
            return Err(io::ErrorKind::InvalidInput.into());
        }
        if data.len() > STREAM_CHUNK && data.len() <= 24 << 20 && rayon::current_num_threads() > 1 {
            return parallel::encode(data, level.level());
        }
        let mut bits = Writer::default();
        // Те же границы словаря и биты завершения, что у потокового кодера.
        let mut rest = data;
        while rest.len() > STREAM_CHUNK {
            crate::checkpoint()?;
            let (part, next) = rest.split_at(STREAM_CHUNK);
            append(&mut bits, part, level.level(), false);
            rest = next;
        }
        crate::checkpoint()?;
        append(&mut bits, rest, level.level(), true);
        bits.align();
        Ok(bits.bytes)
    }
}
impl<W: Write> DeflateEncoder<W> {
    /// Принимает непрерывный поток с заданной глубиной поиска.
    pub fn new(output: W, level: Compression) -> Self {
        Self {
            output,
            input: Vec::new(),
            level: level.level(),
            bits: Writer::default(),
        }
    }
    /// Возвращает ссылку на получателя сжатых байтов.
    pub fn get_ref(&self) -> &W {
        &self.output
    }
    fn emit(&mut self, last: bool) -> io::Result<()> {
        crate::checkpoint()?;
        if self.level == 0 {
            let n = self.input.len() as u16;
            self.bits.put(usize::from(last), 3);
            self.bits.align();
            self.bits.bytes.extend(n.to_le_bytes());
            self.bits.bytes.extend((!n).to_le_bytes());
            self.bits.bytes.extend_from_slice(&self.input);
        } else {
            append(&mut self.bits, &self.input, self.level, last);
        }
        if last {
            self.bits.align()
        }
        self.output.write_all(&self.bits.bytes)?;
        self.bits.bytes.clear();
        self.input.clear();
        Ok(())
    }
    /// Записывает завершающий блок и возвращает получателя.
    pub fn finish(mut self) -> io::Result<W> {
        self.emit(true)?;
        Ok(self.output)
    }
}
impl<W: Write> Write for DeflateEncoder<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        let cap = if self.level == 0 { 65535 } else { STREAM_CHUNK };
        if self.input.len() == cap {
            self.emit(false)?
        }
        let n = b.len().min(cap - self.input.len());
        self.input.extend_from_slice(&b[..n]);
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        if !self.input.is_empty() {
            self.emit(false)?
        }
        self.output.flush()
    }
}

const fn slots<const N: usize>(table: &[usize]) -> [u8; N] {
    let mut out = [0; N];
    let mut i = 0;
    let mut slot = 0;
    while i < N {
        if slot + 1 < table.len() && i >= table[slot + 1] {
            slot += 1;
        }
        out[i] = slot as u8;
        i += 1;
    }
    out
}
const LEN_SLOT: [u8; 259] = slots(&LENGTH);
static DIST_SLOT: [u8; 32769] = slots(&DISTANCE);

#[cfg(test)]
mod machine_tests {
    #[test]
    fn selects_short_matches_only_for_varying_suffixes() {
        let mut data = Vec::new();
        for n in 0..128u8 {
            data.extend_from_slice(&[0x48, 0x8b, 0x45, n]);
        }
        assert!(super::prefers_triples(&data));
        assert!(!super::prefers_triples(&data[..511]));
        assert!(!super::prefers_triples(&[0; 512]));
        assert!(!super::prefers_triples(&[0xff; 512]));
    }
}
