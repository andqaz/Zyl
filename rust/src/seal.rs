//! Совместимый с Go защищённый поток ZYL. Тег длины проверяется до чтения записей.
use aes_gcm::{
    Aes256Gcm, KeyInit, Nonce,
    aead::{AeadInPlace, OsRng, rand_core::RngCore},
};
use anyhow::{Context, Result, ensure};
use argon2::{Algorithm, Argon2, Params, Version};
use std::{
    fs::File,
    io::{self, Read, Seek, SeekFrom, Write},
};
use zeroize::Zeroizing;
const CHUNK: usize = 256 << 10;
const MAGIC: &[u8; 8] = b"ZYL\x1aE\x01\r\n";
struct Cipher {
    header: [u8; 40],
    aes: Aes256Gcm,
}
impl Cipher {
    fn new(header: [u8; 40], password: &[u8]) -> Result<Self> {
        ensure!(
            &header[..8] == MAGIC && (1..=4096).contains(&password.len()),
            "invalid header or password"
        );
        let mut key = Zeroizing::new([0; 32]);
        let params = Params::new(65536, 3, 4, Some(32)).map_err(|e| anyhow::anyhow!("{e}"))?;
        Argon2::new(Algorithm::Argon2id, Version::V0x13, params)
            .hash_password_into(password, &header[8..], &mut *key)
            .map_err(|e| anyhow::anyhow!("{e}"))?;
        Ok(Self {
            header,
            aes: Aes256Gcm::new((&*key).into()),
        })
    }
    fn transform(
        &self,
        data: &mut Vec<u8>,
        index: u64,
        footer: bool,
        decrypt: bool,
    ) -> io::Result<()> {
        let mut n = [0; 12];
        n[0] = footer as u8;
        n[4..].copy_from_slice(&index.to_be_bytes());
        let nonce = Nonce::from(n);
        let r = if decrypt {
            self.aes.decrypt_in_place(&nonce, &self.header, data)
        } else {
            self.aes.encrypt_in_place(&nonce, &self.header, data)
        };
        r.map_err(|_| {
            io::Error::new(
                io::ErrorKind::InvalidData,
                "invalid password or damaged archive",
            )
        })
    }
}
struct Seal<'a> {
    out: &'a mut dyn Write,
    key: Cipher,
    size: u64,
    buf: Zeroizing<Vec<u8>>,
}
impl Seal<'_> {
    fn emit(&mut self) -> io::Result<()> {
        if !self.buf.is_empty() {
            self.key
                .transform(&mut self.buf, (self.size - 1) / CHUNK as u64, false, false)?;
            self.out.write_all(&self.buf)?;
            self.buf.clear()
        }
        Ok(())
    }
}
impl Write for Seal<'_> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        let n = b.len().min(CHUNK - self.buf.len());
        self.size += n as u64;
        if self.size > u32::MAX as u64 * CHUNK as u64 {
            return Err(io::Error::other("encrypted stream limit"));
        }
        self.buf.extend(&b[..n]);
        if self.buf.len() == CHUNK {
            self.emit()?
        }
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        self.out.flush()
    }
}
pub(crate) fn write(
    out: &mut dyn Write,
    password: &[u8],
    encode: impl FnOnce(&mut dyn Write) -> Result<()>,
) -> Result<()> {
    let mut header = [0; 40];
    header[..8].copy_from_slice(MAGIC);
    OsRng
        .try_fill_bytes(&mut header[8..])
        .ok()
        .context("random salt")?;
    let key = Cipher::new(header, password)?;
    out.write_all(&header)?;
    let mut writer = Seal {
        out,
        key,
        size: 0,
        buf: Zeroizing::new(Vec::with_capacity(CHUNK + 16)),
    };
    encode(&mut writer)?;
    writer.emit()?;
    let mut tail = writer.size.to_le_bytes().to_vec();
    writer.key.transform(&mut tail, 0, true, false)?;
    out.write_all(&tail)?;
    Ok(())
}
struct Open<R> {
    f: R,
    key: Cipher,
    total: u64,
    left: u64,
    index: u64,
    buf: Zeroizing<Vec<u8>>,
    at: usize,
}
impl<R: Read> Read for Open<R> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        if self.at == self.buf.len() && self.left != 0 {
            let n = self.left.min(CHUNK as u64) as usize;
            self.buf.resize(n + 16, 0);
            self.f.read_exact(&mut self.buf)?;
            self.key.transform(&mut self.buf, self.index, false, true)?;
            self.at = 0;
            self.index += 1;
            self.left -= n as u64;
        }
        let n = b.len().min(self.buf.len() - self.at);
        b[..n].copy_from_slice(&self.buf[self.at..self.at + n]);
        self.at += n;
        Ok(n)
    }
}
impl<R: Read + Seek> Seek for Open<R> {
    fn seek(&mut self, at: SeekFrom) -> io::Result<u64> {
        let current = self.total - self.left - (self.buf.len() - self.at) as u64;
        let pos = match at {
            SeekFrom::Start(v) => Some(v),
            SeekFrom::Current(n) => current.checked_add_signed(n),
            SeekFrom::End(n) => self.total.checked_add_signed(n),
        }
        .filter(|v| *v <= self.total)
        .ok_or_else(|| io::Error::other("invalid encrypted offset"))?;
        if pos == current {
            return Ok(pos);
        }
        let index = pos / CHUNK as u64;
        self.f
            .seek(SeekFrom::Start(40 + index * (CHUNK as u64 + 16)))?;
        self.index = index;
        self.left = self.total - index * CHUNK as u64;
        self.buf.clear();
        self.at = 0;
        // Даже при чтении одного байта сначала проверяем тег всего фрагмента.
        if !pos.is_multiple_of(CHUNK as u64) {
            self.read_exact(&mut [0])?;
            self.at = (pos % CHUNK as u64) as usize;
        }
        Ok(pos)
    }
}
pub(crate) trait Source: Read + Seek {}
impl<R: Read + Seek> Source for R {}
pub(crate) fn open(mut f: impl Read + Seek + 'static, password: &[u8]) -> Result<Box<dyn Source>> {
    let mut h = [0; 40];
    f.read_exact(&mut h)?;
    let key = Cipher::new(h, password)?;
    let end = f.seek(SeekFrom::End(-24))?;
    let mut footer = vec![0; 24];
    f.read_exact(&mut footer)?;
    key.transform(&mut footer, 0, true, true)?;
    let left = u64::from_le_bytes(footer[..8].try_into()?);
    ensure!(
        left <= u32::MAX as u64 * CHUNK as u64
            && end == 40 + left + 16 * left.div_ceil(CHUNK as u64)
    );
    f.seek(SeekFrom::Start(40))?;
    Ok(Box::new(Open {
        f,
        key,
        total: left,
        left,
        index: 0,
        buf: Zeroizing::new(vec![]),
        at: 0,
    }))
}

/// Открывает только целые фрагменты с проверенным тегом. Неполный хвост отбрасывается.
pub(crate) fn prefix(mut f: File, password: &[u8]) -> Result<Box<dyn Read>> {
    let size = f.metadata()?.len();
    if size < 40 {
        return Ok(Box::new(io::empty()));
    }
    let mut h = [0; 40];
    f.read_exact(&mut h)?;
    let key = Cipher::new(h, password)?;
    let count = (size - 40) / (CHUNK as u64 + 16);
    ensure!(count <= u32::MAX as u64);
    let left = count * CHUNK as u64;
    Ok(Box::new(Open {
        f,
        key,
        total: left,
        left,
        index: 0,
        buf: Zeroizing::new(vec![]),
        at: 0,
    }))
}
