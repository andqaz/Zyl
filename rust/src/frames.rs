//! Последовательный поток с проверкой контрольных сумм и завершающего каталога.
use crate::output::{Action, Output};
use crate::{
    MAGIC,
    blocks::{BLOCK, decode},
    index::{Index, LIMIT},
};
use anyhow::{Result, ensure};
use byteorder::{ByteOrder, LittleEndian as Le};
use sha2_fast::{Digest, Sha256};
use std::io::{self, BufReader, Read};
use std::sync::Arc;
pub(crate) struct Frames {
    file: BufReader<Box<dyn Read>>,
    hash: Sha256,
    pub(crate) index: Index,
    pub(crate) version: u8,
    pub(crate) pos: u64,
    base: Arc<Vec<u8>>,
    history: Vec<u8>,
    buf: Arc<Vec<u8>>,
    at: usize,
    number: usize,
}
impl Frames {
    pub(crate) fn open(f: Box<dyn Read>) -> Result<Self> {
        let mut file = BufReader::new(f);
        let mut magic = [0; 8];
        file.read_exact(&mut magic)?;
        let version = magic[5];
        let mut check = *MAGIC;
        check[5] = version;
        ensure!(
            magic == check && matches!(version, 1..=4 | 8 | 11 | 12 | crate::blocks::WIDE),
            "unsupported container"
        );
        Ok(Self {
            file,
            hash: Sha256::new_with_prefix(magic),
            index: Index::default(),
            version,
            pos: 0,
            base: Arc::default(),
            history: Vec::new(),
            buf: Arc::default(),
            at: 0,
            number: 0,
        })
    }
    fn next(&mut self) -> Result<()> {
        ensure!(self.number == 0 || self.buf.len() == BLOCK);
        crate::control::checkpoint()?;
        let mut h = [0; 9];
        let width = if self.version == 2 { 8 } else { 9 };
        self.file.read_exact(&mut h[..width])?;
        let n = Le::read_u32(&h) as usize;
        let m = Le::read_u32(&h[4..]) as usize;
        if self.version == 2 && m < n {
            h[8] = 1
        }
        ensure!(
            m > 0 && m <= n && n <= BLOCK && (h[8] == 0) == (m == n),
            "frame size"
        );
        let mut data = vec![0; m];
        self.file.read_exact(&mut data)?;
        crate::progress::report("", m as u64 + width as u64);
        self.hash.update(&h[..width]);
        self.hash.update(&data);
        if self.version >= 3 {
            self.index.frame(&h, &Sha256::digest(&data))?;
        }
        if self.number.is_multiple_of(8) {
            self.base = Arc::default()
        }
        ensure!(self.version >= 8 || h[8] != 4);
        let wide = self.version == crate::blocks::WIDE;
        ensure!(
            if wide { h[8] != 4 } else { h[8] != 6 },
            "wrong dictionary version"
        );
        if wide && self.number.is_multiple_of(crate::blocks::GROUP) {
            self.history.clear();
        }
        self.buf = Arc::new(if h[8] == 0 {
            data
        } else {
            decode(
                h[8],
                &data,
                n,
                if wide { &self.history } else { &self.base },
            )?
        });
        if wide {
            self.history.extend_from_slice(&self.buf);
        } else if self.number.is_multiple_of(8) && n == BLOCK {
            self.base = self.buf.clone()
        }
        self.number += 1;
        self.at = 0;
        Ok(())
    }
    pub(crate) fn inline(&mut self, size: u64) -> Option<(Arc<Vec<u8>>, std::ops::Range<usize>)> {
        if self.version == 1 || size > (self.buf.len() - self.at) as u64 {
            return None;
        }
        let start = self.at;
        self.pos += size;
        self.at += size as usize;
        Some((self.buf.clone(), start..self.at))
    }
    pub(crate) fn transfer(&mut self, mut remaining: u64, out: &Output) -> Result<()> {
        while remaining > 0 {
            if self.version == 1 {
                let n = remaining.min(BLOCK as u64) as usize;
                let mut b = vec![0; n];
                self.read_exact(&mut b)?;
                if out.active() {
                    out.send(Action::Data(Arc::new(b), 0..n))?
                }
                remaining -= n as u64;
                continue;
            }
            if self.at == self.buf.len() {
                self.next()?
            }
            let n = remaining.min((self.buf.len() - self.at) as u64) as usize;
            if out.active() {
                out.send(Action::Data(self.buf.clone(), self.at..self.at + n))?
            }
            self.pos += n as u64;
            self.at += n;
            remaining -= n as u64;
        }
        Ok(())
    }
    pub(crate) fn finish(mut self) -> Result<()> {
        ensure!(self.at == self.buf.len(), "trailing data");
        let mut end = [0; 9];
        let width = match self.version {
            1 => 0,
            2 => 8,
            _ => 9,
        };
        self.file.read_exact(&mut end[..width])?;
        ensure!(end == [0; 9]);
        self.hash.update(&end[..width]);
        if self.version < 3 {
            let mut digest = [0; 32];
            self.file.read_exact(&mut digest)?;
            ensure!(self.hash.finalize()[..] == digest && self.file.read(&mut [0])? == 0);
            return Ok(());
        }
        let mut tail = vec![];
        self.file.take((LIMIT + 73) as u64).read_to_end(&mut tail)?;
        ensure!((72..=LIMIT + 72).contains(&tail.len()));
        let n = tail.len() - 72;
        ensure!(Le::read_u64(&tail[n..]) == n as u64);
        self.hash.update(&tail[..n + 40]);
        ensure!(
            self.hash.finalize()[..] == tail[n + 40..],
            "archive SHA-256"
        );
        ensure!(
            Sha256::digest(&tail[..n + 8])[..] == tail[n + 8..n + 40],
            "index SHA-256"
        );
        if self.version == 3 {
            self.index.legacy_check(&tail[..n])
        } else {
            self.index.check_index(&tail[..n])
        }
    }
}
impl Read for Frames {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        if b.is_empty() {
            return Ok(0);
        }
        if self.version == 1 {
            let n = self.file.read(b)?;
            self.hash.update(&b[..n]);
            self.pos += n as u64;
            return Ok(n);
        }
        if self.at == self.buf.len() {
            self.next().map_err(io::Error::other)?
        }
        let n = b.len().min(self.buf.len() - self.at);
        b[..n].copy_from_slice(&self.buf[self.at..self.at + n]);
        self.pos += n as u64;
        self.at += n;
        Ok(n)
    }
}
