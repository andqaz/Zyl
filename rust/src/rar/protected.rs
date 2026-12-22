//! Записи шифрования RAR 5. Обвязка контейнера использует проверенные
//! примитивы RustCrypto. Ключи выводятся только для открываемого файла.
use super::native::{number, take};
use aes::{
    Aes256,
    cipher::{BlockDecrypt, KeyInit},
};
use anyhow::{Context, Result, ensure};
use hmac::{Hmac, Mac};
use sha2::{Digest, Sha256};
use std::io::Read;
use subtle::ConstantTimeEq;
use zeroize::Zeroizing;

pub(super) struct Record {
    salt: [u8; 16],
    pub(super) iv: [u8; 16],
    rounds: u32,
    verify: Option<[u8; 8]>,
    tweaked: bool,
}
pub(super) struct Keys {
    key: Zeroizing<[u8; 32]>,
    auth: Option<Zeroizing<[u8; 32]>>,
}
impl Record {
    /// Сверяет параметры непрерывного CBC-потока. Флаг проверки открытых
    /// данных RAR ставит только в последнем томе.
    pub fn same_stream(&self, other: &Self) -> bool {
        self.salt == other.salt
            && self.iv == other.iv
            && self.rounds == other.rounds
            && self.verify == other.verify
    }
    pub fn parse(mut b: &[u8], file: bool) -> Result<Self> {
        ensure!(number(&mut b)? == 0, "unknown RAR encryption version");
        let flags = number(&mut b)?;
        let log = take(&mut b, 1)?[0];
        ensure!(log <= 20 && flags <= 3, "invalid RAR KDF parameters");
        let salt = take(&mut b, 16)?.try_into()?;
        let iv = if file {
            take(&mut b, 16)?.try_into()?
        } else {
            [0; 16]
        };
        let verify = if flags & 1 != 0 {
            let value = take(&mut b, 8)?;
            let digest = take(&mut b, 4)?;
            ensure!(
                &Sha256::digest(value)[..4] == digest,
                "RAR password record checksum"
            );
            Some(value.try_into()?)
        } else {
            None
        };
        ensure!(b.is_empty());
        Ok(Self {
            salt,
            iv,
            rounds: 1 << log,
            verify,
            tweaked: flags & 2 != 0,
        })
    }
    pub fn keys(&self, password: Option<&[u8]>) -> Result<Keys> {
        let password = password.context("password required")?;
        let derive = |extra| {
            let mut bytes = Zeroizing::new([0u8; 32]);
            pbkdf2::pbkdf2_hmac::<Sha256>(
                password,
                &self.salt,
                self.rounds + extra,
                bytes.as_mut(),
            );
            bytes
        };
        if let Some(check) = self.verify {
            let mut test = Zeroizing::new([0u8; 8]);
            for (i, &v) in derive(32).iter().enumerate() {
                test[i % 8] ^= v
            }
            ensure!(
                bool::from(test.as_slice().ct_eq(&check)),
                "wrong RAR password"
            );
        }
        Ok(Keys {
            key: derive(0),
            auth: self.tweaked.then(|| derive(16)),
        })
    }
    pub fn decrypt(&self, keys: &Keys, bytes: &mut [u8]) -> Result<()> {
        keys.decrypt(&mut self.iv.clone(), bytes)
    }
}
impl Keys {
    pub(super) fn decrypt(&self, iv: &mut [u8; 16], bytes: &mut [u8]) -> Result<()> {
        ensure!(bytes.len().is_multiple_of(16), "invalid RAR ciphertext");
        let cipher = Aes256::new((&*self.key).into());
        for chunk in bytes.as_chunks_mut::<16>().0 {
            let next = *chunk;
            cipher.decrypt_block((&mut *chunk).into());
            for (v, &k) in chunk.iter_mut().zip(iv.iter()) {
                *v ^= k
            }
            *iv = next
        }
        Ok(())
    }
    pub fn header(&self, file: &mut impl Read) -> Result<Vec<u8>> {
        let mut iv = [0; 16];
        file.read_exact(&mut iv)?;
        let mut buf = vec![0; 16];
        file.read_exact(&mut buf)?;
        self.decrypt(&mut iv, &mut buf)?;
        let mut b = &buf[4..];
        let n = number(&mut b)?;
        ensure!(n < 1 << 21);
        let end = 16 - b.len() + n as usize;
        buf.resize(end.next_multiple_of(16), 0);
        file.read_exact(&mut buf[16..])?;
        self.decrypt(&mut iv, &mut buf[16..])?;
        buf.truncate(end);
        Ok(buf)
    }
    /// В зашифрованном RAR5 HMAC защищает хеш уже распакованной записи.
    pub fn authenticate(&self, hash: [u8; 32]) -> Result<[u8; 32]> {
        let Some(ref auth) = self.auth else {
            return Ok(hash);
        };
        let mut mac = <Hmac<Sha256> as Mac>::new_from_slice(auth.as_slice())?;
        mac.update(&hash);
        Ok(mac.finalize().into_bytes().into())
    }
    pub fn check(&self, crc: u32) -> Result<u32> {
        let Some(ref auth) = self.auth else {
            return Ok(crc);
        };
        let mut mac = <Hmac<Sha256> as Mac>::new_from_slice(auth.as_slice())?;
        mac.update(&crc.to_le_bytes());
        let mut result = [0; 4];
        for (i, &v) in mac.finalize().into_bytes().iter().enumerate() {
            result[i % 4] ^= v
        }
        Ok(u32::from_le_bytes(result))
    }
}
