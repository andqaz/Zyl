//! Совместимость с WinZip AES и чтение старого ZipCrypto.
//! Для новых защищённых записей используются AES-256 и отдельная соль.
use aes::cipher::{KeyIvInit, StreamCipher};
use hmac::{Hmac, Mac};
use sha1::Sha1;
use std::io::{self, Read, Write};
use subtle::ConstantTimeEq;
use zeroize::Zeroizing;

pub(super) struct Keys {
    cipher: Box<dyn StreamCipher>,
    mac: Hmac<Sha1>,
}
impl Keys {
    fn derive(password: &[u8], salt: &[u8]) -> (Self, [u8; 2]) {
        let n = 2 * salt.len();
        let mut bytes = Zeroizing::new([0u8; 66]);
        pbkdf2::pbkdf2_hmac::<Sha1>(password, salt, 1000, &mut bytes[..2 * n + 2]);
        let iv = 1u128.to_le_bytes();
        macro_rules! ctr {
            ($t:ty) => {
                Box::new(ctr::Ctr128LE::<$t>::new_from_slices(&bytes[..n], &iv).unwrap())
            };
        }
        let cipher: Box<dyn StreamCipher> = match n {
            16 => ctr!(aes::Aes128),
            24 => ctr!(aes::Aes192),
            _ => ctr!(aes::Aes256),
        };
        (
            Self {
                cipher,
                mac: Hmac::<Sha1>::new_from_slice(&bytes[n..2 * n]).unwrap(),
            },
            [bytes[2 * n], bytes[2 * n + 1]],
        )
    }
    pub(super) fn start(w: &mut impl Write, p: &[u8]) -> io::Result<Self> {
        let mut salt = [0; 16];
        getrandom::getrandom(&mut salt).map_err(|_| io::Error::other("ZIP entropy"))?;
        let (keys, check) = Self::derive(p, &salt);
        w.write_all(&salt)?;
        w.write_all(&check)?;
        Ok(keys)
    }
    pub(super) fn encrypt(&mut self, b: &mut [u8]) {
        self.cipher.apply_keystream(b);
        self.mac.update(b)
    }
    pub(super) fn finish(self, w: &mut impl Write) -> io::Result<()> {
        w.write_all(&self.mac.finalize().into_bytes()[..10])
    }
}
pub(super) struct Protected<R> {
    input: R,
    left: u64,
    keys: Option<Keys>,
    legacy: [u32; 3],
}
impl<R: Read> Protected<R> {
    pub(super) fn open(
        input: R,
        p: &[u8],
        strength: Option<u8>,
        size: u64,
        check: u8,
    ) -> io::Result<Self> {
        let mut s = Self {
            input,
            left: size,
            keys: None,
            legacy: [0x12345678, 0x23456789, 0x34567890],
        };
        let invalid = || {
            io::Error::new(
                io::ErrorKind::InvalidData,
                "wrong password or invalid ZIP encryption",
            )
        };
        if let Some(kind) = strength {
            if !(1..=3).contains(&kind) {
                return Err(invalid());
            }
            let n = 4 * (1 + kind as usize);
            s.left = size.checked_sub((n + 12) as u64).ok_or_else(invalid)?;
            let mut head = [0; 18];
            s.input.read_exact(&mut head[..n + 2])?;
            let (keys, verifier) = Keys::derive(p, &head[..n]);
            if !bool::from(verifier.ct_eq(&head[n..n + 2])) {
                return Err(invalid());
            }
            if s.left == 0 {
                let mut tag = [0; 10];
                s.input.read_exact(&mut tag)?;
                if !bool::from(keys.mac.finalize().into_bytes()[..10].ct_eq(&tag)) {
                    return Err(invalid());
                }
            } else {
                s.keys = Some(keys)
            }
        } else {
            for &b in p {
                s.update(b)
            }
            let mut head = [0; 12];
            s.read_exact(&mut head)?;
            if head[11] != check {
                return Err(invalid());
            }
        }
        Ok(s)
    }
    fn update(&mut self, b: u8) {
        fn crc(v: u32, b: u8) -> u32 {
            let mut h = zyl_codecs::crc32::Hasher::new_with_initial(!v);
            h.update(&[b]);
            !h.finalize()
        }
        let [a, b1, c] = &mut self.legacy;
        *a = crc(*a, b);
        *b1 = b1
            .wrapping_add(*a & 255)
            .wrapping_mul(134775813)
            .wrapping_add(1);
        *c = crc(*c, (*b1 >> 24) as u8);
    }
}
impl<R: Read> Read for Protected<R> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        let n = self.left.min(b.len() as u64) as usize;
        if n == 0 {
            return Ok(0);
        }
        self.input.read_exact(&mut b[..n])?;
        self.left -= n as u64;
        if let Some(keys) = &mut self.keys {
            keys.mac.update(&b[..n]);
            keys.cipher.apply_keystream(&mut b[..n]);
            if self.left == 0 {
                let mut tag = [0; 10];
                self.input.read_exact(&mut tag)?;
                if !bool::from(keys.mac.clone().finalize().into_bytes()[..10].ct_eq(&tag)) {
                    return Err(io::Error::other("ZIP authentication failed"));
                }
            }
        } else {
            for v in &mut b[..n] {
                let k = self.legacy[2] | 2;
                *v ^= (k.wrapping_mul(k ^ 1) >> 8) as u8;
                self.update(*v)
            }
        }
        Ok(n)
    }
}
