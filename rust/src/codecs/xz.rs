//! Минимальный контейнер XZ с фильтром LZMA2. Проверяет заголовки,
//! индекс каждого блока и контрольные суммы до возврата данных.
use super::{
    branch::{Arch, Stream},
    lzma,
};
use anyhow::{Context, Result, bail, ensure};
use std::sync::OnceLock;
fn crc64(data: &[u8], prior: u64) -> u64 {
    static TABLE: OnceLock<[u64; 256]> = OnceLock::new();
    let table = TABLE.get_or_init(|| {
        std::array::from_fn(|i| {
            let mut n = i as u64;
            for _ in 0..8 {
                n = (n >> 1) ^ if n & 1 != 0 { 0xc96c5795d7870f42 } else { 0 }
            }
            n
        })
    });
    let mut crc = !prior;
    for &b in data {
        crc = table[(crc as u8 ^ b) as usize] ^ (crc >> 8)
    }
    !crc
}
fn number(mut n: usize, out: &mut Vec<u8>) {
    while n >= 128 {
        out.push((n as u8) | 128);
        n >>= 7
    }
    out.push(n as u8)
}
fn check(out: &mut Vec<u8>, from: usize) {
    out.extend(crate::crc32::hash(&out[from..]).to_le_bytes())
}
fn pad(out: &mut Vec<u8>) {
    out.resize(out.len().next_multiple_of(4), 0)
}
const MAGIC: &[u8] = b"\xfd7zXZ\0";
fn take<'a>(b: &mut &'a [u8], n: usize) -> Result<&'a [u8]> {
    let (v, tail) = b.split_at_checked(n).context("short XZ record")?;
    *b = tail;
    Ok(v)
}
fn var(b: &mut &[u8]) -> Result<u64> {
    let mut n = 0;
    for shift in (0..63).step_by(7) {
        let c = take(b, 1)?[0];
        ensure!(shift == 0 || c != 0, "noncanonical XZ integer");
        n |= u64::from(c & 127) << shift;
        if c < 128 {
            return Ok(n);
        }
    }
    bail!("invalid XZ integer")
}

use super::lz_reader::Lzma2Reader;
use sha2::Digest;
use std::io::{self, BufRead, Read, Write};
struct Counter<W> {
    out: W,
    n: usize,
}
impl<W: Write> Write for Counter<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        let n = self.out.write(b)?;
        self.n += n;
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        self.out.flush()
    }
}
fn trailer(records: &[(usize, usize)], flags: [u8; 2]) -> Vec<u8> {
    let mut bytes = vec![0];
    number(records.len(), &mut bytes);
    for &(packed, size) in records {
        number(packed, &mut bytes);
        number(size, &mut bytes)
    }
    pad(&mut bytes);
    check(&mut bytes, 0);
    let mut tail = (bytes.len() as u32 / 4 - 1).to_le_bytes().to_vec();
    tail.extend(flags);
    bytes.extend(crate::crc32::hash(&tail).to_le_bytes());
    bytes.extend(tail);
    bytes.extend(b"YZ");
    bytes
}
/// Кодер XZ с одним непрерывным потоком LZMA2.
pub struct Encoder<W> {
    encoder: super::branch::Writer<lzma::Writer<Counter<W>>>,
    hash: crate::crc32::Hasher,
    size: usize,
}
impl<W: Write> Encoder<W> {
    /// Записывает заголовок со словарём 1 МиБ и CRC32.
    pub fn new(mut out: W, level: u32) -> io::Result<Self> {
        let mut h = MAGIC.to_vec();
        h.extend([0, 1]);
        check(&mut h, 6);
        out.write_all(&h)?;
        Ok(Self {
            encoder: super::branch::Writer::plain(
                lzma::Writer::second(Counter { out, n: 0 }, level, lzma::DICT as u32),
                None,
            ),
            hash: crate::crc32::Hasher::new(),
            size: 0,
        })
    }
    fn begin(&mut self, b: &[u8]) -> io::Result<()> {
        self.encoder.arch = Arch::detect(b);
        let mut head = match self.encoder.arch {
            Some(arch) => vec![2, 1, arch as u8, 0, 33, 1, 16, 0],
            None => vec![2, 0, 33, 1, 16, 0, 0, 0],
        };
        check(&mut head, 0);
        self.encoder.inner.destination().out.write_all(&head)
    }
    /// Завершает блок и выдаёт индекс только после успешной записи данных.
    pub fn finish(mut self) -> io::Result<W> {
        if self.size == 0 {
            self.begin(&[])?;
        }
        let Counter { mut out, n } = self.encoder.finish()?.finish()?;
        out.write_all(&[0; 3][..n.next_multiple_of(4) - n])?;
        out.write_all(&self.hash.finalize().to_le_bytes())?;
        out.write_all(&trailer(&[(16 + n, self.size)], [0, 1]))?;
        Ok(out)
    }
}
impl<W: Write> Write for Encoder<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        if b.is_empty() {
            return Ok(0);
        }
        if self.size == 0 {
            self.begin(b)?;
        }
        let n = self.encoder.write(b)?;
        self.size += n;
        self.hash.update(&b[..n]);
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        self.encoder.flush()
    }
}
fn expect(reader: &mut impl Read, mut bytes: &[u8]) -> Result<()> {
    let mut buf = [0; 1024];
    while !bytes.is_empty() {
        let n = bytes.len().min(buf.len());
        reader.read_exact(&mut buf[..n])?;
        ensure!(buf[..n] == bytes[..n], "XZ integrity check failed");
        bytes = &bytes[n..];
    }
    Ok(())
}
enum Payload<R> {
    Raw(Lzma2Reader<R>),
    Filtered(Stream<Lzma2Reader<R>>),
}
struct Block<R> {
    reader: Payload<R>,
    size: usize,
    header: usize,
    stored: Option<u64>,
    raw: Option<u64>,
    crc: crate::crc32::Hasher,
    wide: u64,
    hash: sha2::Sha256,
}
/// Читает XZ по блокам с проверкой индекса, включая сцепленные потоки.
pub struct Reader<R> {
    input: Option<R>,
    block: Option<Block<R>>,
    flags: [u8; 2],
    records: Vec<(usize, usize)>,
    header: bool,
    done: bool,
}
impl<R: BufRead> Reader<R> {
    /// Вход должен начинаться с заголовка XZ.
    pub fn new(input: R) -> Self {
        Self {
            input: Some(input),
            block: None,
            flags: [0; 2],
            records: Vec::new(),
            header: true,
            done: false,
        }
    }
    fn next(&mut self) -> Result<()> {
        let r = self.input.as_mut().context("missing XZ input")?;
        if self.header {
            expect(r, MAGIC)?;
            r.read_exact(&mut self.flags)?;
            ensure!(self.flags[0] == 0 && matches!(self.flags[1], 0 | 1 | 4 | 10));
            expect(r, &crate::crc32::hash(&self.flags).to_le_bytes())?;
            self.header = false;
        }
        let mut n = [0];
        r.read_exact(&mut n)?;
        if n[0] == 0 {
            let index = trailer(&self.records, self.flags);
            expect(r, &index[1..])?;
            self.records.clear();
            let mut padding = 0;
            while r.fill_buf()?.first() == Some(&0) {
                r.consume(1);
                padding += 1usize
            }
            ensure!(padding % 4 == 0, "XZ padding");
            self.header = true;
            self.done = r.fill_buf()?.is_empty();
            return Ok(());
        }
        ensure!(self.records.len() < 1 << 20);
        let len = n[0] as usize * 4;
        let mut head = vec![0; len];
        head[0] = n[0];
        r.read_exact(&mut head[1..])?;
        expect(r, &crate::crc32::hash(&head).to_le_bytes())?;
        ensure!(head[1] & 63 <= 1, "unsupported XZ filters");
        let mut fields = &head[2..];
        let stored = (head[1] & 64 != 0).then(|| var(&mut fields)).transpose()?;
        let raw = (head[1] & 128 != 0).then(|| var(&mut fields)).transpose()?;
        let branch = if head[1] & 1 != 0 {
            let arch = match var(&mut fields)? {
                4 => Arch::X86,
                5 => Arch::Ppc,
                6 => Arch::Ia64,
                7 => Arch::Arm,
                8 => Arch::Thumb,
                9 => Arch::Sparc,
                10 => Arch::Arm64,
                11 => Arch::RiscV,
                _ => bail!("unsupported XZ filter"),
            };
            let address = match var(&mut fields)? {
                0 => 0,
                4 => u32::from_le_bytes(take(&mut fields, 4)?.try_into()?),
                _ => bail!("invalid BCJ properties"),
            };
            Some((arch, address))
        } else {
            None
        };
        ensure!(var(&mut fields)? == 33 && var(&mut fields)? == 1);
        let prop = take(&mut fields, 1)?[0];
        ensure!(prop <= 40 && fields.iter().all(|&c| c == 0));
        let dict = if prop == 40 {
            u32::MAX
        } else {
            (2u32 + u32::from(prop & 1)) << (11 + prop / 2)
        };
        let reader = Lzma2Reader::new(self.input.take().context("missing input")?, dict)?;
        self.block = Some(Block {
            reader: match branch {
                Some((arch, address)) => {
                    Payload::Filtered(Stream::new(reader, arch, address, false))
                }
                None => Payload::Raw(reader),
            },
            size: 0,
            header: len + 4,
            stored,
            raw,
            crc: crate::crc32::Hasher::new(),
            wide: 0,
            hash: sha2::Sha256::new(),
        });
        Ok(())
    }
    fn pull(&mut self, b: &mut [u8]) -> Result<usize> {
        while !self.done {
            let Some(block) = self.block.as_mut() else {
                self.next()?;
                continue;
            };
            let n = match &mut block.reader {
                Payload::Raw(r) => r.read(b)?,
                Payload::Filtered(r) => r.read(b)?,
            };
            if n != 0 {
                block.size += n;
                match self.flags[1] {
                    1 => block.crc.update(&b[..n]),
                    4 => block.wide = crc64(&b[..n], block.wide),
                    10 => block.hash.update(&b[..n]),
                    _ => {}
                }
                return Ok(n);
            }
            let block = self.block.take().context("missing block")?;
            let reader = match block.reader {
                Payload::Raw(r) => r,
                Payload::Filtered(r) => r.inner,
            };
            let used = reader.consumed;
            ensure!(
                block.stored.is_none_or(|s| s == used as u64)
                    && block.raw.is_none_or(|s| s == block.size as u64)
            );
            let mut r = reader.inner();
            expect(&mut r, &[0; 3][..used.next_multiple_of(4) - used])?;
            let check = match self.flags[1] {
                0 => 0,
                1 => {
                    expect(&mut r, &block.crc.finalize().to_le_bytes())?;
                    4
                }
                4 => {
                    expect(&mut r, &block.wide.to_le_bytes())?;
                    8
                }
                _ => {
                    expect(&mut r, &block.hash.finalize())?;
                    32
                }
            };
            self.records.push((block.header + used + check, block.size));
            self.input = Some(r);
        }
        Ok(0)
    }
}
impl<R: BufRead> Read for Reader<R> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        if b.is_empty() {
            return Ok(0);
        }
        self.pull(b).map_err(io::Error::other)
    }
}
