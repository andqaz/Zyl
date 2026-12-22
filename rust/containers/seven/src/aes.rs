//! Формат AES-256 в 7z. Параметры берутся из свойств кодера.
//! Дополнение до границы блока не включается в распакованный размер.
use super::Password;
use aes::{
    Aes256,
    cipher::{BlockDecrypt, BlockEncrypt, KeyInit},
};
use anyhow::{Result, ensure};
use sha2::{Digest, Sha256};
use std::io::{self, Read, Write};
use zeroize::Zeroizing;

pub(super) struct Cipher {
    aes: Aes256,
    chain: [u8; 16],
}
impl Cipher {
    pub fn create(password: &Password) -> Result<(Self, Vec<u8>)> {
        let mut params = vec![0; 34];
        params[..2].copy_from_slice(&[0xc0 | 19, 255]);
        getrandom::getrandom(&mut params[2..]).map_err(|_| io::Error::other("7z entropy"))?;
        Ok((Self::parse(password, &params)?, params))
    }
    pub fn parse(password: &Password, p: &[u8]) -> Result<Self> {
        ensure!(!password.0.is_empty(), "password required");
        ensure!(!p.is_empty());
        let cycles = p[0] & 63;
        let (salt, iv) = if p[0] & 192 == 0 {
            (&[][..], &[][..])
        } else {
            ensure!(p.len() >= 2);
            let s = usize::from((p[0] >> 7) + (p[1] >> 4));
            let v = usize::from(((p[0] >> 6) & 1) + (p[1] & 15));
            ensure!(2 + s + v == p.len());
            (&p[2..2 + s], &p[2 + s..])
        };
        let mut key = Zeroizing::new([0u8; 32]);
        if cycles == 63 {
            for (dst, b) in key.iter_mut().zip(salt.iter().chain(password.0.iter())) {
                *dst = *b
            }
        } else {
            ensure!(
                cycles <= 24
                    && (salt.len() + password.0.len() + 8).saturating_mul(1usize << cycles)
                        <= 1 << 30,
                "7z key derivation limit"
            );
            let mut hash = Sha256::new();
            for counter in 0..1u64 << cycles {
                hash.update(salt);
                hash.update(&*password.0);
                hash.update(counter.to_le_bytes())
            }
            key.copy_from_slice(&hash.finalize())
        }
        let mut chain = [0; 16];
        chain[..iv.len()].copy_from_slice(iv);
        Ok(Self {
            aes: Aes256::new((&*key).into()),
            chain,
        })
    }
}
pub(super) struct Encrypt<W> {
    out: W,
    cipher: Option<Cipher>,
    used: usize,
    pub size: u64,
}
impl<W: Write> Encrypt<W> {
    pub fn new(out: W, cipher: Option<Cipher>) -> Self {
        Self {
            out,
            cipher,
            used: 0,
            size: 0,
        }
    }
    pub fn finish(mut self) -> io::Result<u64> {
        let size = self.size;
        if self.used > 0 {
            self.write_all(&[0; 16][self.used..])?
        }
        self.out.flush()?;
        Ok(size)
    }
}
impl<W: Write> Write for Encrypt<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        if let Some(c) = &mut self.cipher {
            for &v in b {
                c.chain[self.used] ^= v;
                self.used += 1;
                if self.used == 16 {
                    c.aes.encrypt_block((&mut c.chain).into());
                    self.out.write_all(&c.chain)?;
                    self.used = 0
                }
            }
        } else {
            self.out.write_all(b)?
        }
        self.size += b.len() as u64;
        Ok(b.len())
    }
    fn flush(&mut self) -> io::Result<()> {
        self.out.flush()
    }
}
pub(super) struct Decrypt<R> {
    input: R,
    c: Cipher,
    buf: [u8; 16],
    pos: usize,
    left: u64,
}
impl<R: Read> Decrypt<R> {
    pub fn new(input: R, c: Cipher, left: u64) -> Self {
        Self {
            input,
            c,
            buf: [0; 16],
            pos: 16,
            left,
        }
    }
}
impl<R: Read> Read for Decrypt<R> {
    fn read(&mut self, out: &mut [u8]) -> io::Result<usize> {
        let count = out.len().min(self.left as usize);
        for v in &mut out[..count] {
            if self.pos == 16 {
                self.input.read_exact(&mut self.buf)?;
                let next = self.buf;
                self.c.aes.decrypt_block((&mut self.buf).into());
                for (x, y) in self.buf.iter_mut().zip(self.c.chain) {
                    *x ^= y
                }
                self.c.chain = next;
                self.pos = 0;
            }
            *v = self.buf[self.pos];
            self.pos += 1
        }
        self.left -= count as u64;
        Ok(count)
    }
}
