//! Восстанавливает индекс по потоку, чтобы проверять пути и смещения независимо от входных данных.
use anyhow::{Result, ensure};
use byteorder::{LittleEndian as Le, ReadBytesExt};
use sha2_fast::{Digest, Sha256};
pub(crate) const LIMIT: usize = 128 << 20;
#[derive(Default)]
pub(crate) struct Index {
    legacy: Vec<[u8; 24]>,
    frames: Vec<u8>,
    directory: Vec<u8>,
    paths: Vec<u8>,
    last: String,
    offset: u64,
    count: u32,
}
fn var(mut n: u64, v: &mut Vec<u8>) {
    while n >= 128 {
        v.push(n as u8 | 128);
        n >>= 7
    }
    v.push(n as u8)
}
impl Index {
    fn check(&self) -> Result<()> {
        ensure!(
            8 + self.frames.len() + self.paths.len() + self.directory.len() <= LIMIT,
            "index too large"
        );
        Ok(())
    }
    pub(crate) fn legacy_file(&mut self, path: &str, pos: u64) -> Result<()> {
        ensure!(self.legacy.len() < LIMIT / 24);
        let mut entry = [0; 24];
        entry[..16].copy_from_slice(&Sha256::digest(path.as_bytes())[..16]);
        entry[16..].copy_from_slice(&pos.to_le_bytes());
        self.legacy.push(entry);
        Ok(())
    }
    pub(crate) fn legacy_check(&mut self, bytes: &[u8]) -> Result<()> {
        self.legacy.sort_unstable();
        let mut head = self.head();
        head.truncate(head.len() - 4);
        ensure!(bytes.strip_prefix(head.as_slice()) == Some(self.legacy.as_flattened()));
        Ok(())
    }
    pub(crate) fn file(&mut self, path: &str, pos: u64) -> Result<()> {
        if self.count.is_multiple_of(64) {
            self.directory
                .extend((self.paths.len() as u32).to_le_bytes());
            self.last.clear();
            self.offset = 0
        }
        let common = self
            .last
            .bytes()
            .zip(path.bytes())
            .take_while(|(a, b)| a == b)
            .count();
        var(common as u64, &mut self.paths);
        var((path.len() - common) as u64, &mut self.paths);
        self.paths.extend(&path.as_bytes()[common..]);
        var(pos - self.offset, &mut self.paths);
        self.offset = pos;
        self.last.clear();
        self.last.push_str(path);
        self.count += 1;
        self.check()
    }
    pub(crate) fn frame(&mut self, h: &[u8], digest: &[u8]) -> Result<()> {
        self.frames.extend(h);
        self.frames.extend(digest);
        self.check()
    }
    fn head(&self) -> Vec<u8> {
        let mut b = ((self.frames.len() / 41) as u32).to_le_bytes().to_vec();
        b.extend(&self.frames);
        b.extend(self.count.to_le_bytes());
        b.extend(&self.directory);
        b
    }
    /// Упаковывает таблицу путей в независимые страницы прежнего формата.
    /// Смещения остаются логическими, а заголовки входят в расчёт экономии.
    fn packed_paths(&self) -> Result<Option<Vec<u8>>> {
        const PAGE: usize = 64 * 1024;
        const MAX_PACKED: usize = 4 * 1024 * 1024;
        let limit = self.paths.len().saturating_sub(8).min(MAX_PACKED);
        let mut packed = Vec::new();
        for part in self.paths.chunks(PAGE) {
            crate::control::checkpoint()?;
            let compressed = crate::blocks::compress(part, 5)?;
            let bytes = if compressed.len() < part.len() {
                compressed.as_slice()
            } else {
                part
            };
            if packed.len() + 8 + bytes.len() >= limit {
                return Ok(None);
            }
            packed.extend((part.len() as u32).to_le_bytes());
            packed.extend((bytes.len() as u32).to_le_bytes());
            packed.extend_from_slice(bytes);
        }
        Ok(Some(packed))
    }

    /// Завершает индекс и подписывает его физическое представление SHA-256.
    pub(crate) fn finish(self, compress: bool) -> Result<Vec<u8>> {
        let mut b = if compress
            // Даже один каталог с несколькими десятками записей содержит
            // повторяющиеся суффиксы. packed_paths учитывает цену заголовков.
            && self.paths.len() >= 512
            && let Some(packed) = self.packed_paths()?
        {
            let mut out = vec![0; 4];
            out.extend((self.paths.len() as u32).to_le_bytes());
            out.extend(self.head());
            out.extend(packed);
            out
        } else {
            let mut out = self.head();
            out.extend(self.paths);
            out
        };
        b.extend((b.len() as u64).to_le_bytes());
        b.extend(Sha256::digest(&b));
        Ok(b)
    }
    pub(crate) fn check_index(&self, mut bytes: &[u8]) -> Result<()> {
        let packed = bytes.starts_with(&[0; 4]);
        if packed {
            bytes = &bytes[4..];
            ensure!(bytes.read_u32::<Le>()? as usize == self.paths.len())
        }
        bytes = bytes
            .strip_prefix(self.head().as_slice())
            .ok_or_else(|| anyhow::anyhow!("index mismatch"))?;
        let mut paths = self.paths.as_slice();
        if packed {
            while !paths.is_empty() {
                let n = bytes.read_u32::<Le>()? as usize;
                let m = bytes.read_u32::<Le>()? as usize;
                ensure!(n <= 65536 && n <= paths.len() && m > 0 && m <= n && m <= bytes.len());
                let part = &bytes[..m];
                if n == m {
                    ensure!(paths.starts_with(part))
                } else {
                    ensure!(crate::blocks::inflate(part, n)? == paths[..n])
                }
                paths = &paths[n..];
                bytes = &bytes[m..];
            }
        }
        ensure!(bytes == paths, "path index mismatch");
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn short_tables_and_store_keep_plain_index() {
        for (count, compress) in [(3, true), (10000, false)] {
            let mut index = Index::default();
            index.frame(&[1; 9], &[3; 32]).unwrap();
            for i in 0..count {
                index.file(&format!("notes/{i:05}"), i * 40).unwrap();
            }
            let mut expected = index.head();
            expected.extend_from_slice(&index.paths);
            let encoded = index.finish(compress).unwrap();
            assert_eq!(&encoded[..encoded.len() - 40], expected.as_slice());
        }
    }

    #[test]
    fn compact_directory_respects_page_overhead() {
        let make = || {
            let mut index = Index::default();
            index.frame(&[1; 9], &[2; 32]).unwrap();
            for i in 0..120 {
                index.file(&format!("docs/{i:04}.txt"), i * 100).unwrap();
            }
            assert!((512..4096).contains(&index.paths.len()));
            index
        };
        let packed = make().finish(true).unwrap();
        assert!(packed.len() < make().finish(false).unwrap().len());
        make().check_index(&packed[..packed.len() - 40]).unwrap();
    }

    #[test]
    fn packed_pages_preserve_logical_offsets() {
        let make = || {
            let mut index = Index::default();
            index.frame(&[1; 9], &[2; 32]).unwrap();
            for i in 0..20000 {
                index
                    .file(&format!("docs/chapter-{i:05}.txt"), i * 100)
                    .unwrap();
            }
            index
        };
        let raw = make().finish(false).unwrap();
        let mut packed = make().finish(true).unwrap();
        assert!(packed.starts_with(&[0; 4]));
        assert!(packed.len() < raw.len());
        let n = packed.len() - 40;
        make().check_index(&packed[..n]).unwrap();
        packed[n - 1] ^= 1;
        assert!(make().check_index(&packed[..n]).is_err());
    }
}
