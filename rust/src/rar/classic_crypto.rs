//! Защищённые записи RAR 4 версии 2.9. Обрабатывает CBC-блоки заголовков
//! и данных раздельно. Ключ привязан к паролю и восьмибайтовой соли.
use aes::{
    Aes128,
    cipher::{BlockDecrypt, KeyInit},
};
use anyhow::{Context, Result, ensure};
use sha1::{Digest, Sha1};
use std::io::Read;
use zeroize::Zeroizing;

pub(super) struct Keys {
    key: Zeroizing<[u8; 16]>,
    iv: [u8; 16],
}
impl Keys {
    pub(super) fn derive(password: Option<&[u8]>, salt: &[u8; 8]) -> Result<Self> {
        let text = std::str::from_utf8(password.context("password required")?)?;
        let mut seed = Zeroizing::new(
            text.encode_utf16()
                .flat_map(u16::to_le_bytes)
                .collect::<Vec<_>>(),
        );
        ensure!(seed.len() <= 254, "unsupported legacy RAR password length");
        seed.extend_from_slice(salt);
        let mut iv = [0; 16];
        let mut digest = Sha1::new();
        for round in 0u32..0x40000 {
            digest.update(&*seed);
            digest.update(&round.to_le_bytes()[..3]);
            if round % 0x4000 == 0 {
                crate::control::checkpoint()?;
                iv[(round / 0x4000) as usize] = digest.clone().finalize()[19]
            }
        }
        let mut key = Zeroizing::new([0; 16]);
        key.copy_from_slice(&digest.finalize()[..16]);
        for word in key.as_chunks_mut::<4>().0 {
            word.reverse()
        }
        Ok(Self { key, iv })
    }
    pub(super) fn decrypt(&mut self, data: &mut [u8]) -> Result<()> {
        ensure!(data.len().is_multiple_of(16));
        let cipher = Aes128::new((&*self.key).into());
        for block in data.as_chunks_mut::<16>().0 {
            let next = *block;
            cipher.decrypt_block((&mut *block).into());
            for (v, k) in block.iter_mut().zip(self.iv) {
                *v ^= k
            }
            self.iv = next
        }
        Ok(())
    }
}
pub(super) fn header(file: &mut impl Read, password: Option<&[u8]>) -> Result<Vec<u8>> {
    let mut salt = [0; 8];
    file.read_exact(&mut salt)?;
    let mut keys = Keys::derive(password, &salt)?;
    let mut buf = vec![0; 16];
    file.read_exact(&mut buf)?;
    keys.decrypt(&mut buf)?;
    let n = u16::from_le_bytes([buf[5], buf[6]]) as usize;
    ensure!(
        n >= 7 && matches!(buf[2], 0x74..=0x7b),
        "wrong RAR password"
    );
    buf.resize(n.next_multiple_of(16), 0);
    file.read_exact(&mut buf[16..])?;
    keys.decrypt(&mut buf[16..])?;
    buf.truncate(n);
    Ok(buf)
}
