//! Читает индекс 7z и проверяет контрольные суммы файлов и целых Solid-блоков.
use super::*;
use anyhow::Context;
use catalog::Cursor;
use std::io::{self, Read, Seek, SeekFrom};
/// Потоковый доступ к содержимому 7z.
pub struct ArchiveReader<R> {
    source: R,
    archive: Archive,
    password: Password,
}
struct Member<'a, R> {
    inner: R,
    crc: zyl_codecs::crc32::Hasher,
    all: Option<&'a mut zyl_codecs::crc32::Hasher>,
}
impl<R: Read> Read for Member<'_, R> {
    fn read(&mut self, out: &mut [u8]) -> io::Result<usize> {
        let n = self.inner.read(out)?;
        self.crc.update(&out[..n]);
        if let Some(all) = &mut self.all {
            all.update(&out[..n]);
        }
        Ok(n)
    }
}
impl<R: Read + Seek> ArchiveReader<R> {
    /// Загружает только каталог. Проверяет диапазоны и CRC до выдачи записей.
    pub fn new(mut source: R, password: Password) -> Result<Self> {
        let len = source.seek(SeekFrom::End(0))?;
        source.rewind()?;
        let mut h = [0; 32];
        source.read_exact(&mut h)?;
        ensure!(&h[..6] == SIGNATURE && h[6] == 0, "invalid 7z signature");
        checksum(
            Some(u32::from_le_bytes(h[8..12].try_into()?)),
            zyl_codecs::crc32::hash(&h[12..]),
        )?;
        let mut end = u64::from_le_bytes(h[12..20].try_into()?)
            .checked_add(32)
            .context("header offset")?;
        let size = u64::from_le_bytes(h[20..28].try_into()?);
        ensure!(end <= len && size <= len - end && size <= HEADER_LIMIT);
        source.seek(SeekFrom::Start(end))?;
        let mut bytes = vec![0; size as usize];
        source.read_exact(&mut bytes)?;
        checksum(
            Some(u32::from_le_bytes(h[28..].try_into()?)),
            zyl_codecs::crc32::hash(&bytes),
        )?;
        if bytes.first() == Some(&23) {
            let mut cur = Cursor(&bytes[1..]);
            let blocks = cur.streams(end)?;
            ensure!(cur.0.is_empty());
            bytes.clear();
            for b in blocks {
                ensure!(b.size() <= HEADER_LIMIT - bytes.len() as u64);
                for (_, s) in &b.packed {
                    end = end.min(s.offset)
                }
                let start = bytes.len();
                let n = decode::stream(&mut source, &b, &password)?
                    .take(b.size() + 1)
                    .read_to_end(&mut bytes)?;
                ensure!(n as u64 == b.size());
                checksum(b.crc, zyl_codecs::crc32::hash(&bytes[start..]))?;
                let mut off = start;
                for (size, crc) in b.members {
                    let next = off + size as usize;
                    ensure!(next <= bytes.len());
                    checksum(crc, zyl_codecs::crc32::hash(&bytes[off..next]))?;
                    off = next
                }
            }
        }
        let archive = if bytes.is_empty() && size == 0 {
            Archive::default()
        } else {
            ensure!(bytes.first() == Some(&1), "invalid 7z header or password");
            Cursor(&bytes[1..]).archive(end)?
        };
        Ok(Self {
            source,
            archive,
            password,
        })
    }
    /// Метаданные без распаковки содержимого.
    pub fn archive(&self) -> &Archive {
        &self.archive
    }
    /// Извлекает независимые записи с ограниченным упреждающим чтением.
    /// Для Solid, больших словарей и шифрования сохраняет потоковый режим.
    /// При ошибке записи или CRC получатель обязан отбросить временное дерево.
    pub fn extract_entries(
        &mut self,
        callback: impl FnMut(&ArchiveEntry, &mut dyn Read) -> io::Result<bool>,
    ) -> Result<()> {
        if parallel::supported(&self.archive.blocks) {
            parallel::extract(&mut self.source, &self.archive, callback)
        } else {
            self.for_each_entries(callback)
        }
    }

    /// Обходит файлы по порядку. Возврат false прекращает чтение для предпросмотра.
    pub fn for_each_entries(
        &mut self,
        mut callback: impl FnMut(&ArchiveEntry, &mut dyn Read) -> io::Result<bool>,
    ) -> Result<()> {
        let mut files = self.archive.files.iter();
        for b in &self.archive.blocks {
            let encrypted = b.coders.iter().any(|c| c.id == AES);
            let verify = |result: Result<()>| {
                if encrypted {
                    result.context("invalid password or damaged 7z stream")
                } else {
                    result
                }
            };
            let mut body = decode::stream(&mut self.source, b, &self.password)?;
            let mut all = zyl_codecs::crc32::Hasher::new();
            for _ in &b.members {
                let entry = loop {
                    let e = files.next().context("missing 7z entry")?;
                    if e.has_stream {
                        break e;
                    }
                    if !callback(e, &mut io::empty())? {
                        return Ok(());
                    }
                };
                let mut m = Member {
                    inner: body.by_ref().take(entry.size),
                    crc: zyl_codecs::crc32::Hasher::new(),
                    all: b.crc.map(|_| &mut all),
                };
                if !callback(entry, &mut m)? {
                    return Ok(());
                }
                io::copy(&mut m, &mut io::sink())?;
                if m.inner.limit() != 0 {
                    return verify(Err(anyhow::anyhow!("short 7z stream")));
                }
                verify(checksum(entry.crc, m.crc.finalize()))?;
            }
            ensure!(body.read(&mut [0])? == 0, "extra 7z data");
            verify(checksum(b.crc, all.finalize()))?;
        }
        for e in files {
            ensure!(!e.has_stream);
            if !callback(e, &mut io::empty())? {
                break;
            }
        }
        Ok(())
    }
}
