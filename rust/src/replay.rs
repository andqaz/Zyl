//! Повторное использование готовых кадров прерванного снимка.
//! Содержимое сверяется с новым проходом по источнику, включая метаданные.
//! Криптографическая оболочка при этом всегда записывается заново.
use crate::{
    MAGIC,
    blocks::{self, BLOCK},
    pack::Packet,
};
use anyhow::{Result, ensure};
use byteorder::{ByteOrder, LittleEndian as Le};
use sha2_fast::{Digest, Sha256};
use std::{
    fs::File,
    io::{self, BufReader, Read},
};
pub(crate) struct Replay {
    input: BufReader<Box<dyn Read>>,
    ended: bool,
    wide: bool,
}
impl Replay {
    pub(crate) fn open(file: File, pw: Option<&[u8]>, wide: bool) -> Result<Self> {
        let input: Box<dyn Read> = if let Some(pass) = pw {
            crate::seal::prefix(file, pass)?
        } else {
            Box::new(file)
        };
        let mut input = BufReader::new(input);
        let mut magic = [0; 8];
        let ended = !complete(&mut input, &mut magic)?;
        let mut expected = *MAGIC;
        if wide {
            expected[5] = blocks::WIDE;
        }
        ensure!(ended || magic == expected, "invalid checkpoint");
        Ok(Self { input, ended, wide })
    }
    pub(crate) fn packet(&mut self, current: &[u8], anchor: &[u8]) -> Result<Option<Packet>> {
        if self.ended {
            return Ok(None);
        }
        let mut header = [0; 9];
        if !complete(&mut self.input, &mut header)? || header == [0; 9] {
            self.ended = true;
            return Ok(None);
        }
        let n = Le::read_u32(&header) as usize;
        let m = Le::read_u32(&header[4..]) as usize;
        ensure!(
            n <= BLOCK && m > 0 && m <= n && (m == n) == (header[8] == 0),
            "invalid checkpoint frame"
        );
        let mut payload = vec![0; m];
        if !complete(&mut self.input, &mut payload)? {
            self.ended = true;
            return Ok(None);
        }
        // Время доступа файла может обновиться при чтении. Перекодируем только
        // отличающиеся блоки. Ссылка кодека 4 проверяется с НОВЫМ опорным кадром.
        ensure!(if self.wide {
            header[8] != 4
        } else {
            header[8] != 6
        });
        if n != current.len() || blocks::decode(header[8], &payload, n, anchor)? != current {
            return Ok(None);
        }
        let hash = Sha256::digest(&payload).into();
        Ok(Some((header, payload, hash)))
    }
}
fn complete(r: &mut impl Read, b: &mut [u8]) -> Result<bool> {
    match r.read_exact(b) {
        Ok(()) => Ok(true),
        Err(e) if e.kind() == io::ErrorKind::UnexpectedEof => Ok(false),
        Err(e) => Err(e.into()),
    }
}
