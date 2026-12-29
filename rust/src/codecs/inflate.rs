//! Потоковый RFC 1951 для ZIP, GZIP, CAB и восстановления.
//! Забирает из входа ровно байты блока, не затрагивая трейлер контейнера.
use super::{copy_match, deflate::*};
use anyhow::{Context, Result, bail, ensure};
use std::io::{self, BufRead, Read};
#[path = "inflate_fast.rs"]
mod fast;

struct Bits<'a> {
    src: &'a mut dyn BufRead,
    value: u32,
    bits: usize,
}
impl Bits<'_> {
    #[inline]
    fn pull(&mut self) -> Result<()> {
        let byte = *self.src.fill_buf()?.first().context("short DEFLATE")?;
        self.src.consume(1);
        self.value |= u32::from(byte) << self.bits;
        self.bits += 8;
        Ok(())
    }
    fn pop(&mut self, n: usize) -> Result<usize> {
        while self.bits < n {
            self.pull()?;
        }
        let v = self.value as usize & ((1 << n) - 1);
        self.value >>= n;
        self.bits -= n;
        Ok(v)
    }
}
// В таблице длины биты 0..2 содержат число добавочных битов,
// 3..10 — базовую длину минус три. Маркер отличает их от литералов.
// Вместе с четырьмя битами длины кода запись занимает прежние 16 бит.
const MATCH_TAG: usize = 1 << 11;
const BASE_MASK: usize = 255;
struct Tree {
    lookup: Vec<u16>,
    mask: usize,
}
impl Tree {
    fn new(lens: &[u8], strict: bool) -> Result<Self> {
        let max = *lens.iter().max().unwrap_or(&0);
        // Распределяем символы по длине один раз, сохраняя канонический
        // порядок. На динамических блоках это убирает до 14 обходов алфавита.
        ensure!(max <= 15 && lens.len() <= 288, "invalid DEFLATE alphabet");
        let mut ends = [0usize; 16];
        for &len in lens {
            ends[len as usize] += 1;
        }
        ends[0] = 0;
        let mut start = 0;
        for count in &mut ends {
            let n = *count;
            *count = start;
            start += n;
        }
        let mut symbols = [0u16; 288];
        for (index, &len) in lens.iter().enumerate() {
            if len != 0 {
                let dest = &mut ends[len as usize];
                let symbol = if (257..=285).contains(&index) {
                    let i = index - 257;
                    MATCH_TAG | ((LENGTH[i] - 3) << 3) | LBITS[i]
                } else {
                    index
                };
                symbols[*dest] = (symbol as u16) << 4 | u16::from(len);
                *dest += 1;
            }
        }
        // Каждая ступень полностью заполняет вторую половину таблицы.
        // Не обнуляем заранее до 64 КиБ для каждого дерева.
        let mut lookup = Vec::with_capacity(1 << max);
        lookup.push(0u16);
        let mut code = 0usize;
        for len in 1..=max {
            code *= 2;
            // Коды записаны младшими битами вперёд. Удвоение таблицы
            // тиражирует все более короткие коды за одну непрерывную копию.
            let half = 1usize << (len - 1);
            lookup.extend_from_within(..half);
            let index = len as usize;
            let group = &symbols[ends[index - 1]..ends[index]];
            ensure!(
                code + group.len() <= 1 << len,
                "oversubscribed DEFLATE tree"
            );
            for &entry in group {
                let first = code.reverse_bits() >> (usize::BITS - u32::from(len));
                lookup[first] = entry;
                code += 1;
            }
        }
        ensure!(
            code == lookup.len() || (!strict && max <= 1),
            "incomplete DEFLATE tree"
        );
        Ok(Self {
            mask: lookup.len() - 1,
            lookup,
        })
    }
    #[inline]
    fn get(&self, b: &mut Bits) -> Result<usize> {
        loop {
            let v = self.lookup[b.value as usize & self.mask] as usize;
            let len = v & 15;
            if len != 0 && len <= b.bits {
                b.value >>= len;
                b.bits -= len;
                return Ok(v >> 4);
            }
            ensure!(b.bits < 15, "invalid DEFLATE code");
            b.pull()?;
        }
    }
}
fn dynamic(b: &mut Bits) -> Result<(Tree, Tree)> {
    let n = b.pop(5)? + 257;
    let d = b.pop(5)? + 1;
    let m = b.pop(4)? + 4;
    ensure!(n <= 286 && d <= 32);
    let mut aux = [0; 19];
    for &i in &ORDER[..m] {
        aux[i] = b.pop(3)? as u8
    }
    let codes = Tree::new(&aux, true)?;
    // RFC 1951: до 286 длин литералов и 32 длин дистанций.
    let mut lengths = [0u8; 286 + 32];
    let mut filled = 0;
    while filled < n + d {
        let (v, count) = match codes.get(b)? {
            16 => (
                *lengths[..filled].last().context("missing length")?,
                b.pop(2)? + 3,
            ),
            17 => (0, b.pop(3)? + 3),
            18 => (0, b.pop(7)? + 11),
            k => (k as u8, 1),
        };
        ensure!(filled + count <= n + d);
        lengths[filled..filled + count].fill(v);
        filled += count;
    }
    ensure!(lengths[256] != 0);
    Ok((
        Tree::new(&lengths[..n], false)?,
        Tree::new(&lengths[n..n + d], false)?,
    ))
}

enum Block {
    Start,
    Stored(usize),
    Fixed,
    Dynamic(Tree, Tree),
    End,
}

/// Поток DEFLATE с окном 32 КиБ. Вход остаётся доступен после BFINAL.
pub struct DeflateDecoder<R> {
    reader: R,
    block: Block,
    last: bool,
    value: u32,
    bits: usize,
    output: Vec<u8>,
    cursor: usize,
}
impl<R: BufRead> DeflateDecoder<R> {
    /// Начинает с пустого словаря.
    pub fn new(reader: R) -> Self {
        Self::with_history(reader, &[])
    }
    /// Открывает новый поток с очищенным буфером от предыдущей записи.
    /// Данные и история предыдущего файла не используются при поиске ссылок.
    pub fn with_buffer(reader: R, mut buffer: Vec<u8>) -> Self {
        buffer.clear();
        Self {
            output: buffer,
            ..Self::new(reader)
        }
    }
    /// Возвращает исходный поток и буфер для следующей независимой записи.
    pub fn into_parts(self) -> (R, Vec<u8>) {
        (self.reader, self.output)
    }
    fn with_history(reader: R, history: &[u8]) -> Self {
        Self {
            reader,
            block: Block::Start,
            last: false,
            value: 0,
            bits: 0,
            output: history.to_vec(),
            cursor: history.len(),
        }
    }
    /// Возвращает исходный поток и непрочитанные байты контейнера.
    pub fn into_inner(self) -> R {
        self.reader
    }
    fn fill(&mut self, chunk: usize) -> Result<()> {
        crate::checkpoint()?;
        if self.cursor > 32768 {
            self.output.copy_within(self.cursor - 32768.., 0);
            self.output.truncate(32768);
            self.cursor = 32768;
        }
        let mut b = Bits {
            src: &mut self.reader,
            value: self.value,
            bits: self.bits,
        };
        while self.output.len() - self.cursor < chunk {
            match &mut self.block {
                Block::End => break,
                Block::Start => {
                    self.last = b.pop(1)? != 0;
                    self.block = match b.pop(2)? {
                        0 => {
                            b.bits = 0;
                            b.value = 0;
                            let n = b.pop(16)?;
                            ensure!(b.pop(16)? == n ^ 65535);
                            Block::Stored(n)
                        }
                        1 => Block::Fixed,
                        2 => {
                            let (lit, dist) = dynamic(&mut b)?;
                            Block::Dynamic(lit, dist)
                        }
                        _ => bail!("reserved DEFLATE block"),
                    };
                    continue;
                }
                Block::Stored(n) => {
                    let start = self.output.len();
                    // Забираем байты прямо из BufRead. Не обнуляем будущий
                    // результат и не расширяем окно на целый следующий блок.
                    let mut left = (*n).min(self.cursor + chunk - start);
                    *n -= left;
                    while left > 0 {
                        let src = b.src.fill_buf()?;
                        ensure!(!src.is_empty(), "short stored DEFLATE block");
                        let count = left.min(src.len());
                        self.output.extend_from_slice(&src[..count]);
                        b.src.consume(count);
                        left -= count;
                    }
                    if *n != 0 {
                        break;
                    }
                }
                block => {
                    let (lit, dist) = match block {
                        Block::Dynamic(a, d) => (&*a, &*d),
                        _ => {
                            static FIXED: std::sync::OnceLock<(Tree, Tree)> =
                                std::sync::OnceLock::new();
                            let t = FIXED.get_or_init(|| {
                                (
                                    Tree::new(&fixed(), true).unwrap(),
                                    Tree::new(&[5; 32], true).unwrap(),
                                )
                            });
                            (&t.0, &t.1)
                        }
                    };
                    let limit = self.cursor + chunk;
                    fast::decode(&mut b, lit, dist, &mut self.output, limit)?;
                    if self.output.len() >= limit {
                        break;
                    }
                    let sym = lit.get(&mut b)?;
                    if sym < 256 {
                        self.output.push(sym as u8);
                        continue;
                    }
                    if sym != 256 {
                        ensure!(sym & MATCH_TAG != 0, "reserved DEFLATE code");
                        let n = 3 + ((sym >> 3) & BASE_MASK) + b.pop(sym & 7)?;
                        let j = dist.get(&mut b)?;
                        ensure!(j < 30);
                        let back = DISTANCE[j] + b.pop(DBITS[j])?;
                        ensure!(back <= self.output.len(), "invalid DEFLATE distance");
                        copy_match(&mut self.output, back, n);
                        continue;
                    }
                }
            }
            self.block = if self.last { Block::End } else { Block::Start };
        }
        self.value = b.value;
        self.bits = b.bits;
        Ok(())
    }
}
impl DeflateDecoder<&[u8]> {
    /// Возвращает срез единственного несжатого блока без копирования.
    /// Для остальных потоков вызывающий код использует обычный декодер.
    /// Проверки размера записи и CRC остаются обязанностью контейнера.
    pub fn stored_slice(input: &[u8]) -> Option<&[u8]> {
        let (&header, rest) = input.split_first()?;
        if header & 7 != 1 {
            return None;
        }
        let (fields, bytes) = rest.split_at_checked(4)?;
        let len = u16::from_le_bytes([fields[0], fields[1]]);
        let inverted = u16::from_le_bytes([fields[2], fields[3]]);
        (len == !inverted && usize::from(len) == bytes.len()).then_some(bytes)
    }

    /// Раскрывает одну запись до 128 КиБ прямо в рабочий буфер ZIP.
    /// Отклоняет обрыв, неверный размер и хвост после завершающего блока.
    /// При ошибке содержимое буфера использовать нельзя.
    pub fn decode_short(input: &[u8], size: usize, buffer: &mut Vec<u8>) -> Result<()> {
        ensure!(size <= 128 << 10, "large DEFLATE entry");
        Self::decode_buffered(input, size, buffer)
    }
    /// Верхняя граница буфера для одиночной записи очереди ZIP.
    pub const MAX_BUFFERED: usize = if cfg!(target_os = "linux") {
        32 << 20
    } else {
        96 << 20
    };

    /// Декодирует до MAX_BUFFERED байтов в один буфер работника ZIP. Размер потока,
    /// признак завершения и отсутствие посторонних байтов обязательны.
    pub fn decode_buffered(input: &[u8], size: usize, buffer: &mut Vec<u8>) -> Result<()> {
        ensure!(size <= Self::MAX_BUFFERED, "large DEFLATE entry");
        #[cfg(feature = "native-deflate")]
        if let Some(result) = crate::native_deflate::decode(input, size, buffer) {
            return result;
        }
        let mut decoder = DeflateDecoder::with_buffer(input, std::mem::take(buffer));
        decoder.output.reserve_exact(size);
        // Дополнительный байт позволяет отличить конец потока от лишних данных.
        decoder.fill(size + 1)?;
        ensure!(
            decoder.output.len() == size && matches!(decoder.block, Block::End),
            "invalid DEFLATE size"
        );
        ensure!(decoder.reader.is_empty(), "trailing ZIP data");
        *buffer = decoder.output;
        Ok(())
    }
}
impl<R: BufRead> Read for DeflateDecoder<R> {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        if buf.is_empty() {
            return Ok(0);
        }
        if self.output.len() == self.cursor {
            self.fill(65536).map_err(io::Error::other)?;
        }
        let n = (&self.output[self.cursor..]).read(buf)?;
        self.cursor += n;
        Ok(n)
    }
}
/// Декодирует ровно один MSZIP-блок с предыдущим словарём.
pub fn mszip(bytes: &[u8], history: &[u8], size: usize) -> Result<Vec<u8>> {
    ensure!(history.len() <= 32768 && size <= 32768);
    let mut d = DeflateDecoder::with_history(bytes, history);
    let mut result = vec![0; size];
    d.read_exact(&mut result)?;
    ensure!(
        d.read(&mut [0])? == 0 && d.into_inner().is_empty(),
        "invalid MSZIP extent"
    );
    Ok(result)
}
