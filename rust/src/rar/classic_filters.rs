//! Извлекает параметры стандартных фильтров RAR4 из описания VM.
//! Байткод архива никогда не исполняется. Для известных программ вызывается
//! проверенное преобразование данных из декодеров RAR.
use super::{huffman::Bits, lz::Filter};
use anyhow::{Result, ensure};

#[derive(Default)]
pub(super) struct Programs {
    known: Vec<(usize, usize)>,
    last: usize,
}

fn number(b: &mut Bits) -> Result<usize> {
    Ok(match b.get(2)? {
        0 => b.get(4)?,
        1 => match b.get(4)? {
            0 => 0xffffff00 | b.get(8)?,
            v => (v << 4) | b.get(4)?,
        },
        2 => b.get(16)?,
        _ => b.get(32)?,
    })
}

impl Programs {
    pub(super) fn read(
        &mut self,
        mut next: impl FnMut() -> Result<u8>,
        pos: usize,
        total: usize,
        work: &mut usize,
    ) -> Result<Filter> {
        let flags = next()? as usize;
        let len = match flags & 7 {
            6 => next()? as usize + 7,
            7 => u16::from_be_bytes([next()?, next()?]) as usize,
            n => n + 1,
        };
        let mut bytes = vec![0u8; len];
        for v in &mut bytes {
            *v = next()?;
        }
        let mut b = Bits::new(&bytes, 8)?;
        if flags & 128 != 0 {
            let id = number(&mut b)?;
            if id == 0 {
                self.known.clear();
            }
            self.last = id.saturating_sub(1);
        }
        let index = self.last;
        ensure!(
            index <= self.known.len() && index < 1024,
            "invalid RAR4 filter index"
        );
        let start = pos + number(&mut b)? + if flags & 64 != 0 { 258 } else { 0 };
        let size = if flags & 32 != 0 {
            number(&mut b)?
        } else {
            self.known.get(index).map_or(0, |v| v.1)
        };
        ensure!(
            size > 0 && size <= 0x40000 && start + size <= total,
            "invalid RAR4 filter range"
        );
        *work += size;
        ensure!(*work <= total * 4, "excessive RAR4 filter chain");
        let mut registers = [0; 2];
        if flags & 16 != 0 {
            let mask = b.get(7)?;
            for i in 0..7 {
                if mask & (1 << i) != 0 {
                    let value = number(&mut b)?;
                    if i < registers.len() {
                        registers[i] = value
                    }
                }
            }
        }
        if index == self.known.len() {
            let length = number(&mut b)?;
            ensure!(length > 0 && length <= len);
            let mut code = vec![0; length];
            for v in &mut code {
                *v = b.get(8)? as u8
            }
            let kind = match (length, zyl_codecs::crc32::hash(&code)) {
                (53, 0xad576887) => 1,
                (57, 0x3cd7e57e) => 2,
                (29, 0x0e06077d) => 0,
                (216, 0xbc85e701) => 4,
                (149, 0x1c2c5dc8) => 5,
                (120, 0x3769893f) => 6,
                (size, crc) => anyhow::bail!("Unsupported RAR4 filter ({size}, {crc:08x})"),
            };
            self.known.push((kind, size));
        }
        let kind = self.known[index].0;
        self.known[index].1 = size;
        if kind == 0 {
            ensure!((1..=1024).contains(&registers[0]));
        }
        Ok(Filter::legacy(start, size, kind, registers))
    }
}
