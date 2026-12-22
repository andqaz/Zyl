//! Строит цепочки декодеров 7z и разделяет доступ к файлу между потоками BCJ2.
use super::*;
use anyhow::Context;
use std::{
    cell::RefCell,
    io::{self, BufReader, Read, Seek, SeekFrom},
    rc::Rc,
};
use zyl_codecs::{Bcj2Reader, backends, branch::Stream};
type Input<'a> = Box<dyn Read + 'a>;
struct Part<R> {
    file: Rc<RefCell<R>>,
    s: Segment,
    crc: zyl_codecs::crc32::Hasher,
}
impl<R: Read + Seek> Read for Part<R> {
    fn read(&mut self, out: &mut [u8]) -> io::Result<usize> {
        let n = self.s.size.min(out.len() as u64) as usize;
        if n == 0 {
            return Ok(0);
        }
        let mut f = self.file.borrow_mut();
        f.seek(SeekFrom::Start(self.s.offset))?;
        f.read_exact(&mut out[..n])?;
        self.s.offset += n as u64;
        self.s.size -= n as u64;
        if let Some(expected) = self.s.crc {
            self.crc.update(&out[..n]);
            if self.s.size == 0 && self.crc.clone().finalize() != expected {
                return Err(io::Error::new(io::ErrorKind::InvalidData, "packed CRC"));
            }
        }
        Ok(n)
    }
}
struct Delta<R> {
    input: R,
    history: Vec<u8>,
    index: usize,
}
impl<R: Read> Read for Delta<R> {
    fn read(&mut self, out: &mut [u8]) -> io::Result<usize> {
        let n = self.input.read(out)?;
        for v in &mut out[..n] {
            *v = v.wrapping_add(self.history[self.index]);
            self.history[self.index] = *v;
            self.index = (self.index + 1) % self.history.len()
        }
        Ok(n)
    }
}
fn coder<'a>(
    c: &Coder,
    mut inputs: Vec<Input<'a>>,
    pw: &Password,
    packed_size: Option<u64>,
) -> Result<Input<'a>> {
    let p = &c.props;
    if c.id == BCJ2 {
        ensure!(inputs.len() == 4);
        return Ok(Box::new(Bcj2Reader::new(inputs, c.size)?));
    }
    ensure!(inputs.len() == 1);
    let input = inputs.remove(0);
    Ok(match c.id.as_slice() {
        [0] => input,
        AES => Box::new(aes::Decrypt::new(input, aes::Cipher::parse(pw, p)?, c.size)),
        [3, 4, 1] => Box::new(zyl_codecs::ppm::Reader::new(input, p, c.size)?),
        [3, 1, 1] => {
            ensure!(p.len() == 5);
            let dict = u32::from_le_bytes(p[1..].try_into()?);
            backends::lzma(input, c.size, p[0], dict)?
        }
        LZMA2 => {
            ensure!(p.len() == 1 && p[0] <= 40);
            let v = p[0] as u32;
            let dict = if v == 40 {
                u32::MAX
            } else {
                (2 + (v & 1)) << (11 + v / 2)
            };
            let input = if let Some(len) = packed_size.filter(|n| {
                (1..=16 << 20).contains(n)
                    && (4 << 20..=32 << 20).contains(&c.size)
                    && dict <= 1 << 20
            }) {
                // Только прямой вход без AES и других промежуточных кодеров.
                // Читаем через Part, чтобы сохранить проверку CRC контейнера.
                let mut bytes = vec![0; len as usize];
                let mut source = input;
                source.read_exact(&mut bytes)?;
                if let Some(data) =
                    zyl_codecs::Lzma2Reader::independent_sections(&bytes, dict, c.size as usize)?
                {
                    return Ok(Box::new(io::Cursor::new(data)));
                }
                Box::new(io::Cursor::new(bytes)) as Input<'a>
            } else {
                input
            };
            let capacity = c.size.clamp(4096, 65536) as usize;
            Box::new(zyl_codecs::Lzma2Reader::buffered_sized(
                BufReader::with_capacity(capacity, input),
                dict,
                c.size,
            )?)
        }
        [4, 1, 8] => Box::new(zyl_codecs::bufread::DeflateDecoder::new(BufReader::new(
            input,
        ))),
        [4, 2, 2] => backends::bzip(input, false),
        [4, 247, 17, 1] => backends::zstandard(input)?,
        [3] => {
            ensure!(p.len() == 1);
            Box::new(Delta {
                input,
                history: vec![0; p[0] as usize + 1],
                index: 0,
            })
        }
        id => {
            use Arch::*;
            let arch = [X86, Ppc, Ia64, Arm, Thumb, Sparc, Arm64, RiscV]
                .into_iter()
                .find(|&a| filter_id(a) == id)
                .context("unsupported 7z method")?;
            let addr = if p.is_empty() {
                0
            } else {
                u32::from_le_bytes(p.as_slice().try_into()?)
            };
            Box::new(Stream::new(input, arch, addr, false))
        }
    })
}
// У 7z AES нет отдельного признака правильности пароля. Ошибка может
// возникнуть только при первом чтении уже созданной цепочки кодеков.
struct ProtectedStream<'a>(Input<'a>);

impl Read for ProtectedStream<'_> {
    fn read(&mut self, out: &mut [u8]) -> io::Result<usize> {
        self.0.read(out).map_err(|e| match e.kind() {
            io::ErrorKind::Other | io::ErrorKind::InvalidData | io::ErrorKind::UnexpectedEof => {
                io::Error::new(
                    e.kind(),
                    format!("invalid password or damaged 7z stream ({e})"),
                )
            }
            _ => e,
        })
    }
}

pub(super) fn stream<'a, R: Read + Seek>(
    r: &'a mut R,
    b: &Block,
    pw: &Password,
) -> Result<Input<'a>> {
    let file = Rc::new(RefCell::new(r));
    let mut slots: Vec<Option<Input<'a>>> = (0..b.links.len()).map(|_| None).collect();
    for (i, s) in &b.packed {
        let part = Part {
            file: file.clone(),
            s: s.clone(),
            crc: zyl_codecs::crc32::Hasher::new(),
        };
        // У LZMA2 уже есть собственный BufReader. Остальным кодерам оставляем
        // буфер для коротких чтений из разделяемого файла.
        let buffered = b
            .coders
            .get(*i)
            .is_some_and(|c| c.start == *i && c.id == LZMA2);
        slots[*i] = Some(if buffered {
            Box::new(part)
        } else {
            Box::new(BufReader::with_capacity(
                s.size.clamp(1, 65536) as usize,
                part,
            ))
        })
    }
    for step in 0..b.coders.len() {
        let (index, c) = b
            .coders
            .iter()
            .enumerate()
            .find(|(_, c)| {
                slots[c.start..c.start + c.inputs]
                    .iter()
                    .all(Option::is_some)
            })
            .context("cyclic 7z graph")?;
        let inputs = slots[c.start..c.start + c.inputs]
            .iter_mut()
            .filter_map(Option::take)
            .collect();
        let packed = b
            .packed
            .iter()
            .find(|(i, _)| *i == c.start)
            .map(|(_, s)| s.size);
        let decoded = coder(c, inputs, pw, packed)?;
        if index == b.last {
            ensure!(step + 1 == b.coders.len());
            if b.coders.iter().any(|c| c.id == AES) {
                return Ok(Box::new(ProtectedStream(decoded)));
            }
            return Ok(decoded);
        }
        let dest = b
            .links
            .iter()
            .position(|&v| v == Some(index))
            .context("invalid 7z graph")?;
        slots[dest] = Some(decoded)
    }
    anyhow::bail!("missing 7z output")
}
