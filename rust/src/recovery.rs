//! Отдельная защита ZYLR для архивов и серий томов. Восстанавливает в новый файл после сверки хешей.
use anyhow::{Context, Result, ensure};
use blake2::{Blake2b, Digest, digest::consts::U32};
use byteorder::{ByteOrder, LittleEndian as Le};
mod parity;
use std::{
    fs::{self, File},
    io::{self, Read, Seek, SeekFrom, Write},
    path::{Path, PathBuf},
};
type Hash = Blake2b<U32>;
const DATA: usize = 8;
const STRIPE: u64 = 65536;
fn part(base: &Path, suffix: &str) -> PathBuf {
    let mut s = base.as_os_str().to_owned();
    s.push(suffix);
    s.into()
}
fn verify(file: impl Read + Seek + 'static, password: Option<&[u8]>) -> Result<()> {
    let reader: Box<dyn Read> = if let Some(pw) = password {
        crate::seal::open(file, pw)?
    } else {
        Box::new(file)
    };
    crate::unpack::read(reader, None, false)
}
struct Layout {
    size: u64,
    volume: u64,
    width: u64,
    parity: usize,
}
impl Layout {
    fn new(size: u64, volume: u64, parity: usize) -> Result<Self> {
        ensure!((1..=1 << 50).contains(&size) && volume <= 1 << 50 && (1..=4).contains(&parity));
        let width = if volume == 0 {
            size.div_ceil(DATA as u64)
        } else {
            volume.min(size)
        };
        ensure!(size.div_ceil(width) <= 100000);
        Ok(Self {
            size,
            volume,
            width,
            parity,
        })
    }
    fn header(&self) -> Vec<u8> {
        let mut b = b"ZYLR\x01\r\n\x1a".to_vec();
        if self.parity != 2 {
            b[4] = 2;
            b[5] = self.parity as u8
        }
        b.extend(self.size.to_le_bytes());
        b.extend(self.volume.to_le_bytes());
        b.extend(Hash::digest(&b));
        b
    }
    fn read(rec: &mut File) -> Result<Self> {
        let mut b = [0; 56];
        rec.read_exact(&mut b)?;
        let parity = if b[4] == 1 { 2 } else { b[5] as usize };
        let l = Self::new(Le::read_u64(&b[8..]), Le::read_u64(&b[16..]), parity)?;
        ensure!(l.header() == b, "invalid recovery header");
        Ok(l)
    }
    fn process(&self, base: &Path, out: &mut File, mut repair: Option<&mut File>) -> Result<()> {
        let code = parity::Code::new(self.parity)?;
        let count = self.size.div_ceil(self.width);
        for group in (0..count).step_by(DATA) {
            let mut files = vec![];
            for i in group..(group + 8).min(count) {
                let path = if self.volume == 0 {
                    base.to_owned()
                } else {
                    part(base, &format!(".{:03}", i + 1))
                };
                let file = match fs::symlink_metadata(&path) {
                    Ok(m) => {
                        ensure!(m.is_file());
                        Some(File::open(path)?)
                    }
                    Err(e) if repair.is_some() && e.kind() == io::ErrorKind::NotFound => None,
                    Err(e) => return Err(e.into()),
                };
                files.push(file);
            }
            for off in (0..self.width).step_by(STRIPE as usize) {
                let n = STRIPE.min(self.width - off) as usize;
                crate::control::checkpoint()?;
                let mut data = vec![vec![0u8; n]; DATA + self.parity];
                let mut missing = [false; DATA];
                for (i, f) in files.iter_mut().enumerate() {
                    let pos = (group + i as u64) * self.width + off;
                    if pos >= self.size {
                        continue;
                    }
                    if let Some(f) = f {
                        f.seek(SeekFrom::Start(if self.volume == 0 { pos } else { off }))?;
                        let len = n.min((self.size - pos) as usize);
                        if let Err(e) = f.read_exact(&mut data[i][..len]) {
                            if repair.is_none() || e.kind() != io::ErrorKind::UnexpectedEof {
                                return Err(e.into());
                            }
                            missing[i] = true
                        }
                    } else {
                        missing[i] = true
                    }
                }
                if let Some(rec) = repair.as_deref_mut() {
                    let mut sums = vec![[0u8; 32]; data.len()];
                    for hash in &mut sums {
                        rec.read_exact(hash)?
                    }
                    for b in &mut data[DATA..] {
                        rec.read_exact(b)?
                    }
                    let mut shards = data
                        .into_iter()
                        .enumerate()
                        .map(|(i, b)| {
                            if (i < DATA && missing[i]) || Hash::digest(&b)[..] != sums[i] {
                                None
                            } else {
                                Some(b)
                            }
                        })
                        .collect::<Vec<_>>();
                    code.reconstruct_data(&mut shards)?;
                    for (i, b) in shards.iter().take(DATA).enumerate() {
                        let bytes = b.as_ref().context("missing shard")?;
                        ensure!(Hash::digest(bytes)[..] == sums[i], "recovery checksum");
                        let pos = (group + i as u64) * self.width + off;
                        if pos < self.size {
                            out.seek(SeekFrom::Start(pos))?;
                            out.write_all(&bytes[..n.min((self.size - pos) as usize)])?;
                        }
                    }
                } else {
                    code.encode(&mut data)?;
                    for b in &data {
                        out.write_all(&Hash::digest(b))?
                    }
                    for b in &data[DATA..] {
                        out.write_all(b)?
                    }
                }
            }
        }
        Ok(())
    }
}
/// Создаёт файл защиты обычного или зашифрованного архива, проверяя исходный поток.
pub fn protect(source: &Path, target: &Path, parity: usize, password: Option<&[u8]>) -> Result<()> {
    let mut temp = tempfile::NamedTempFile::new_in(crate::parent(target)?)?;
    let (base, layout) = if source.extension().is_some_and(|s| s == "001") {
        let parts = crate::volumes::Series::open(source)?;
        let layout = Layout::new(parts.size, parts.width, parity)?;
        verify(parts, password)?;
        (source.with_extension(""), layout)
    } else {
        let file = File::open(source)?;
        let layout = Layout::new(file.metadata()?.len(), 0, parity)?;
        verify(file, password)?;
        (source.to_owned(), layout)
    };
    temp.write_all(&layout.header())?;
    layout.process(&base, temp.as_file_mut(), None)?;
    temp.as_file().sync_all()?;
    temp.persist_noclobber(target)?;
    Ok(())
}
/// Восстанавливает архив из доступных частей и файла защиты. Исходники остаются без изменений.
pub fn repair(base: &Path, target: &Path, password: Option<&[u8]>) -> Result<()> {
    let mut temp = tempfile::NamedTempFile::new_in(crate::parent(target)?)?;
    let base = if base.extension().is_some_and(|s| s == "rec" || s == "001") {
        base.with_extension("")
    } else {
        base.to_owned()
    };
    let mut rec = File::open(part(&base, ".rec"))?;
    let layout = Layout::read(&mut rec)?;
    layout.process(&base, temp.as_file_mut(), Some(&mut rec))?;
    ensure!(rec.read(&mut [0])? == 0);
    temp.as_file().sync_all()?;
    verify(temp.reopen()?, password)?;
    temp.persist_noclobber(target)?;
    Ok(())
}
