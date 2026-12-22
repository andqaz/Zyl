//! Последовательное чтение одной записи RAR5 через границы томов.
//! Контрольные суммы частей относятся к шифротексту, итоговые — к
//! восстановленным данным. Цепочка CBC непрерывна во всех томах.
use super::{blake2sp, native::Entry, parts::Piece, protected::Keys};
use anyhow::{Result, ensure};
use std::{
    fs::File,
    io::{self, Read, Seek, SeekFrom},
};
use zeroize::Zeroizing;
use zyl_codecs::crc32::Hasher;

struct Parts<'a> {
    files: &'a [File],
    pieces: &'a [Piece],
    offset: usize,
    crc: Hasher,
    hash: Option<blake2sp::Hasher>,
}
impl Read for Parts<'_> {
    fn read(&mut self, dst: &mut [u8]) -> io::Result<usize> {
        let Some(piece) = self.pieces.first() else {
            return Ok(0);
        };
        if dst.is_empty() {
            return Ok(0);
        }
        let mut file = &self.files[piece.file];
        if self.offset == 0 {
            file.seek(SeekFrom::Start(piece.position))?;
            self.hash = piece.digest.map(|_| blake2sp::Hasher::new());
        }
        let n = dst.len().min(piece.length - self.offset);
        if n == 0 {
            return Err(io::Error::new(io::ErrorKind::InvalidData, "empty RAR part"));
        }
        file.read_exact(&mut dst[..n])?;
        if piece.crc.is_some() {
            self.crc.update(&dst[..n])
        }
        if let Some(h) = &mut self.hash {
            h.update(&dst[..n])
        }
        self.offset += n;
        if self.offset == piece.length {
            if piece
                .crc
                .is_some_and(|expected| self.crc.clone().finalize() != expected)
                || self.hash.take().map(|h| h.finish()) != piece.digest
            {
                return Err(io::Error::new(
                    io::ErrorKind::InvalidData,
                    "RAR volume checksum mismatch",
                ));
            }
            self.pieces = &self.pieces[1..];
            self.offset = 0;
            self.crc = Hasher::new();
        }
        Ok(n)
    }
}

/// Небольшой буфер выравнивает чтение до полных AES-блоков, даже если
/// очередной заголовок LZ занимает несколько байтов.
pub(super) struct Input<'a> {
    parts: Parts<'a>,
    keys: Option<&'a Keys>,
    classic: Option<super::classic_crypto::Keys>,
    iv: [u8; 16],
    buf: Zeroizing<Vec<u8>>,
    start: usize,
    end: usize,
    left: usize,
}
impl<'a> Input<'a> {
    pub(super) fn new(
        files: &'a [File],
        entry: &'a Entry,
        keys: Option<&'a Keys>,
        password: Option<&[u8]>,
    ) -> Result<Self> {
        ensure!(entry.crypt.is_some() == keys.is_some());
        ensure!(
            (keys.is_none() && entry.salt.is_none()) || entry.packed.is_multiple_of(16),
            "unaligned RAR ciphertext"
        );
        Ok(Self {
            parts: Parts {
                files,
                pieces: &entry.pieces,
                offset: 0,
                crc: Hasher::new(),
                hash: None,
            },
            keys,
            classic: entry
                .salt
                .as_ref()
                .map(|salt| super::classic_crypto::Keys::derive(password, salt))
                .transpose()?,
            iv: entry.crypt.as_ref().map_or([0; 16], |c| c.iv),
            buf: Zeroizing::new(vec![0; 64 << 10]),
            start: 0,
            end: 0,
            left: entry.packed,
        })
    }
}
impl Read for Input<'_> {
    fn read(&mut self, dst: &mut [u8]) -> io::Result<usize> {
        if dst.is_empty() {
            return Ok(0);
        }
        if self.start == self.end {
            if self.left == 0 {
                return Ok(0);
            }
            crate::control::checkpoint().map_err(io::Error::other)?;
            self.end = self.left.min(self.buf.len());
            self.start = 0;
            self.parts.read_exact(&mut self.buf[..self.end])?;
            if let Some(keys) = self.keys {
                keys.decrypt(&mut self.iv, &mut self.buf[..self.end])
                    .map_err(io::Error::other)?;
            }
            if let Some(keys) = &mut self.classic {
                keys.decrypt(&mut self.buf[..self.end])
                    .map_err(io::Error::other)?;
            }
            self.left -= self.end;
        }
        let n = dst.len().min(self.end - self.start);
        dst[..n].copy_from_slice(&self.buf[self.start..self.start + n]);
        self.start += n;
        Ok(n)
    }
}

/// Проверяет итоговый CRC или BLAKE2sp, включая HMAC защищённых записей.
pub(super) struct Check<'a> {
    pub entry: &'a Entry,
    pub keys: Option<&'a Keys>,
}
impl Check<'_> {
    pub(super) fn verify(&self, crc: u32, digest: Option<blake2sp::Hasher>) -> Result<()> {
        ensure!(
            self.entry.crc.is_some() || self.entry.digest.is_some(),
            "missing RAR checksum"
        );
        if let Some(expected) = self.entry.crc {
            let actual = if let Some(k) = self.keys {
                k.check(crc)?
            } else {
                crc
            };
            ensure!(expected == actual, "RAR checksum mismatch");
        }
        if let Some(expected) = self.entry.digest {
            let raw = digest
                .ok_or_else(|| anyhow::anyhow!("missing RAR digest"))?
                .finish();
            let actual = if let Some(k) = self.keys {
                k.authenticate(raw)?
            } else {
                raw
            };
            ensure!(
                bool::from(subtle::ConstantTimeEq::ct_eq(
                    actual.as_slice(),
                    expected.as_slice()
                )),
                "RAR BLAKE2sp mismatch"
            );
        }
        Ok(())
    }
}
