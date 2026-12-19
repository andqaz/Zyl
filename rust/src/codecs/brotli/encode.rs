//! Кодирование самостоятельного блока ZYL в Brotli. Ищет повторы с
//! ограниченной глубиной и выбирает меньший из сжатого и исходного потоков.
use super::{
    COPY, GROUPS, INSERT, extra, invalid,
    write_tree::{Writer, write_tree},
};
use std::io::Result;
#[path = "split.rs"]
mod split;

struct Command {
    start: u32,
    insert: u32,
    copy: u32,
    code: u16,
    dist: u8,
    bits: u32,
}
#[derive(Default)]
struct Plan {
    commands: Vec<Command>,
    literals: Vec<u32>,
    lengths: Vec<u32>,
    offsets: Vec<u32>,
}
fn distance(cache: &mut [usize; 4], d: usize) -> (usize, usize) {
    if cache[0] == d {
        return (0, 0);
    }
    let old = *cache;
    cache.rotate_right(1);
    cache[0] = d;
    if let Some(id) = old.iter().position(|&x| x == d) {
        return (id, 0);
    }
    for (i, &v) in old[..2].iter().enumerate() {
        let gap = d.abs_diff(v);
        if gap <= 3 {
            return (4 + 6 * i + 2 * (gap - 1) + usize::from(d > v), 0);
        }
    }
    let x = d + 3;
    let bits = x.ilog2() as usize - 1;
    (
        16 + 2 * (bits - 1) + ((x >> bits) & 1),
        x & ((1 << bits) - 1),
    )
}
impl Plan {
    fn new() -> Self {
        Self {
            commands: vec![],
            literals: vec![0; 256],
            lengths: vec![0; 704],
            offsets: vec![0; 64],
        }
    }

    fn add(
        &mut self,
        data: &[u8],
        start: usize,
        pos: usize,
        copy: usize,
        (d, bits): (usize, usize),
    ) {
        let insert = pos - start;
        let a = INSERT.partition_point(|&v| v <= insert) - 1;
        let b = COPY.partition_point(|&v| v <= copy) - 1;
        let implicit = d == 0 && a < 8 && b < 16;
        let group = if implicit {
            b / 8
        } else {
            [[2, 3, 6], [4, 5, 8], [7, 9, 10]][a / 8][b / 8]
        };
        let code = group * 64 + 8 * (a % 8) + b % 8;
        self.lengths[code] += 1;
        if !implicit && pos < data.len() {
            self.offsets[d] += 1
        }
        for &v in &data[start..pos] {
            self.literals[v as usize] += 1;
        }
        self.commands.push(Command {
            start: start as u32,
            insert: insert as u32,
            copy: copy as u32,
            code: code as u16,
            dist: d as u8,
            bits: bits as u32,
        });
    }
    fn write(self, data: &[u8], out: &mut Writer) {
        // По одному типу каждого блока, NPOSTFIX=NDIRECT=0, по одному контексту.
        out.put(13, 0);
        let lit = write_tree(out, &self.literals);
        let cmd = write_tree(out, &self.lengths);
        let dist = write_tree(out, &self.offsets);
        for c in self.commands {
            let id = c.code as usize;
            cmd[id].emit(out);
            let (a, b) = GROUPS[id / 64];
            let a = a + (id >> 3 & 7);
            let b = b + (id & 7);
            out.put(extra(&INSERT, a), c.insert as usize - INSERT[a]);
            out.put(extra(&COPY, b), c.copy as usize - COPY[b]);
            let stop = (c.start + c.insert) as usize;
            for &v in &data[c.start as usize..stop] {
                lit[v as usize].emit(out)
            }
            if id >= 128 && stop < data.len() {
                let d = c.dist as usize;
                dist[d].emit(out);
                if d >= 16 {
                    out.put((d - 16) / 2 + 1, c.bits as usize);
                }
            }
        }
    }
}
#[inline]
fn key(data: &[u8], i: usize, shift: usize) -> usize {
    (u32::from_le_bytes(data[i..i + 4].try_into().unwrap()).wrapping_mul(0x9e3779b1) >> shift)
        as usize
}
fn match_len(data: &[u8], p: usize, q: usize) -> usize {
    let mut n = 0;
    while q + n + 8 <= data.len() {
        let a = u64::from_le_bytes(data[p + n..p + n + 8].try_into().unwrap());
        let b = u64::from_le_bytes(data[q + n..q + n + 8].try_into().unwrap());
        if a != b {
            return n + ((a ^ b).trailing_zeros() / 8) as usize;
        }
        n += 8;
    }
    while q + n < data.len() && data[p + n] == data[q + n] {
        n += 1
    }
    n
}
fn parse(data: &[u8], level: u8) -> Plan {
    let mut plan = Plan::new();
    let mut cache = [4, 11, 15, 16];
    let bits = (data.len().next_power_of_two().ilog2() as usize).clamp(8, 16);
    let depth = match level {
        0..=3 => 1,
        4..=6 => 2,
        7..=8 => 4,
        _ => 8,
    };
    let mut table = vec![0u32; depth << bits];
    let mut pos = 0;
    let mut anchor = 0;
    let mut misses = 0;
    while pos + 4 <= data.len() {
        let idx = key(data, pos, 32 - bits) * depth;
        let bucket = &mut table[idx..idx + depth];
        let mut best = 0;
        let mut dist = 0;
        if cache[0] <= pos {
            best = match_len(data, pos - cache[0], pos);
            dist = cache[0];
        }
        for &v in bucket.iter() {
            if v == 0 || best >= 64 {
                break;
            }
            let p = v as usize - 1;
            if pos - p > (1 << 20) - 16 {
                break;
            }
            let n = match_len(data, p, pos);
            if n > best && (best < 3 || n >= best + 2) {
                best = n;
                dist = pos - p;
            }
        }
        bucket.copy_within(..depth - 1, 1);
        bucket[0] = pos as u32 + 1;
        if level >= 7 && (3..32).contains(&best) && pos + 5 <= data.len() {
            let idx = key(data, pos + 1, 32 - bits) * depth;
            if table[idx..idx + depth]
                .iter()
                .take_while(|&&v| v != 0)
                .any(|&v| {
                    let p = v as usize - 1;
                    pos + 1 - p <= (1 << 20) - 16 && match_len(data, p, pos + 1) > best + 1
                })
            {
                pos += 1;
                continue;
            }
        }
        if best < 4 && !(best >= 2 && dist == cache[0]) {
            misses += 1;
            pos += 1 + (misses / 128).min(6);
            continue;
        }
        misses = 0;
        let stop = pos + best;
        if level >= 7 {
            // В следующей строке журнала совпадение часто начинается внутри
            // предыдущей команды. Для длинных серий индексируем лишь края.
            for i in (pos + 1..stop.min(data.len() - 3)).take(64) {
                let idx = key(data, i, 32 - bits) * depth;
                let slot = &mut table[idx..idx + depth];
                slot.copy_within(..depth - 1, 1);
                slot[0] = i as u32 + 1;
            }
        }
        while pos > anchor && pos > dist && data[pos - 1] == data[pos - dist - 1] {
            pos -= 1
        }
        plan.add(data, anchor, pos, stop - pos, distance(&mut cache, dist));
        pos = stop;
        anchor = pos;
    }
    if anchor < data.len() {
        plan.add(data, anchor, data.len(), 2, (0, 0));
    }
    plan
}
/// Кодирует до 1 МиБ с окном 20 бит. Уровень определяет глубину поиска.
/// Возвращает ошибку при превышении предельной длины блока ZYL.
pub fn compress(data: &[u8], level: u8) -> Result<Vec<u8>> {
    if data.len() > 1 << 20 {
        return Err(invalid());
    }
    if data.is_empty() {
        return Ok(vec![0x37]);
    }
    let size = data.len() - 1;
    let n = usize::from(size >= 65536);
    let mut out = Writer::new();
    out.put(4, 7);
    out.put(2, 1);
    out.put(2, n);
    out.put(16 + 4 * n, size);
    let plan = parse(data, level);
    let alternate = if level >= 5 {
        split::encode(&plan, data)
    } else {
        None
    };
    plan.write(data, &mut out);
    out.align();
    if let Some(bytes) = alternate.filter(|v| v.len() < out.bytes.len()) {
        return Ok(bytes);
    }
    if out.bytes.len() > data.len() + 5 {
        out = Writer::new();
        out.put(4, 7);
        out.put(1, 0);
        out.put(2, n);
        out.put(16 + 4 * n, size);
        out.put(1, 1);
        out.align();
        out.bytes.extend_from_slice(data);
        out.bytes.push(3);
    }
    Ok(out.bytes)
}
