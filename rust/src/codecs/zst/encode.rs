//! Потоковая запись кадров Zstandard. Хранит окно для межблочных ссылок,
//! выдаёт несжатый блок при отсутствии экономии и RLE для однотонных блоков.
use super::{
    BLOCK, MAGIC,
    checksum::Hash,
    encode_seq::{Sequence, section},
    search::Matcher,
};
use std::io::{self, Write};
pub(super) const WINDOW: usize = 1 << 20;
/// Сжатие автономного блока формата ZYL с ограниченным окном истории.
pub fn compress(src: &[u8], level: i32) -> io::Result<Vec<u8>> {
    #[cfg(feature = "alternate-codecs")]
    if crate::backends::alternate(src.len() >= 4096 && level <= 9) {
        // Не расширяем словарь даже для плотных уровней. Это предел
        // ZYL, который проверяют и старые версии распаковщика.
        let mut encoder = zstd::stream::Encoder::new(Vec::new(), level)?;
        encoder.window_log(20)?;
        encoder.include_checksum(true)?;
        encoder.write_all(src)?;
        return encoder.finish();
    }
    let mut out = Encoder::new(Vec::new(), level)?;
    out.write_all(src)?;
    out.finish()
}
/// Запись Zstandard без внешнего словаря, с проверкой содержимого xxHash64.
pub struct Encoder<W> {
    out: W,
    search: Matcher,
    history: Vec<u8>,
    cursor: usize,
    offsets: [usize; 3],
    lits: Vec<u8>,
    seq: Vec<Sequence>,
    packed: Vec<u8>,
    hash: Hash,
}
impl<W: Write> Encoder<W> {
    /// Записывает заголовок кадра с окном 1 МиБ и флагом проверки данных.
    pub fn new(mut out: W, level: i32) -> io::Result<Self> {
        out.write_all(&MAGIC.to_le_bytes())?;
        out.write_all(&[4, 80])?;
        Ok(Self {
            out,
            search: Matcher::new(level),
            history: Vec::new(),
            cursor: 0,
            offsets: [1, 4, 8],
            lits: vec![],
            seq: vec![],
            packed: vec![],
            hash: Hash::default(),
        })
    }
    fn block(&mut self, last: bool) -> io::Result<()> {
        let input = &self.history[self.cursor..];
        self.hash.add(input);
        let mut size = input.len();
        let mut kind = 0;
        let mut body = input;
        if size > 1 && input.iter().all(|v| *v == input[0]) {
            kind = 1;
            body = &input[..1]
        } else if size >= 12 {
            self.lits.clear();
            self.seq.clear();
            let mut offsets = self.offsets;
            self.search.parse(
                &self.history,
                self.cursor,
                &mut offsets,
                &mut self.lits,
                &mut self.seq,
            );
            if self.seq.len() <= 0x17eff {
                self.packed.clear();
                section(&self.lits, &self.seq, &mut self.packed)?;
                // Короткие совпадения на малом алфавите иногда обходятся дороже
                // исходных символов. Сравниваем с блоком без последовательностей.
                if self.seq.len() > size / 24
                    && self.packed.len() > size / 8
                    && narrow_alphabet(input)
                {
                    let mut alt = Vec::new();
                    section(input, &[], &mut alt)?;
                    if alt.len() < self.packed.len() {
                        self.packed = alt;
                        offsets = self.offsets;
                    }
                }
                if self.packed.len() < size {
                    kind = 2;
                    size = self.packed.len();
                    body = &self.packed;
                    self.offsets = offsets
                }
            }
        }
        let header = (size << 3) | (kind << 1) | usize::from(last);
        self.out.write_all(&header.to_le_bytes()[..3])?;
        self.out.write_all(body)?;
        self.cursor = self.history.len();
        if self.cursor >= 2 * WINDOW {
            self.history.copy_within(WINDOW.., 0);
            self.history.truncate(self.cursor - WINDOW);
            self.cursor -= WINDOW;
            self.search.shift(WINDOW)
        }
        Ok(())
    }
    /// Записывает последний блок и контрольную сумму, возвращает приёмник.
    pub fn finish(mut self) -> io::Result<W> {
        self.block(true)?;
        self.out.write_all(&self.hash.value().to_le_bytes())?;
        self.out.flush()?;
        Ok(self.out)
    }
}
// Выборка нужна только для решения о втором проходе. Не влияет на декодирование.
fn narrow_alphabet(input: &[u8]) -> bool {
    let mut seen = [false; 256];
    let mut distinct = 0;
    for &v in input
        .iter()
        .step_by((input.len() / 512).max(1) | 1)
        .take(512)
    {
        if !seen[v as usize] {
            seen[v as usize] = true;
            distinct += 1;
            if distinct > 32 {
                return false;
            }
        }
    }
    true
}

impl<W: Write> Write for Encoder<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        if self.history.len() - self.cursor == BLOCK {
            self.block(false)?
        }
        let n = b.len().min(BLOCK - (self.history.len() - self.cursor));
        self.history.extend_from_slice(&b[..n]);
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        if self.cursor < self.history.len() {
            self.block(false)?
        }
        self.out.flush()
    }
}
