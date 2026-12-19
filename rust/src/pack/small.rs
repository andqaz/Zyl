//! Параллельное чтение коротких обычных файлов NTFS. Группа ограничена
//! по числу дескрипторов и объёму. Кодировщик получает прежний порядок
//! записей, включая ссылки. Разреженные файлы идут через обычный путь.
use super::{Writer, header_runs};
use crate::{links, ntfs};
use anyhow::{Context, Result, ensure};
use rayon::prelude::*;
use std::{
    fs::{File, Metadata},
    io::{Read, Write},
    os::windows::fs::{MetadataExt, OpenOptionsExt},
    path::{Path, PathBuf},
};
use windows_sys::Win32::Storage::FileSystem::{
    FILE_ATTRIBUTE_REPARSE_POINT, FILE_ATTRIBUTE_SPARSE_FILE, FILE_FLAG_OPEN_REPARSE_POINT,
};

const GROUP: usize = 384;
const DATA_LIMIT: u64 = 8 << 20;
const MAX_SIZE: u64 = 64 << 10;
struct Short {
    path: PathBuf,
    name: String,
    meta: Metadata,
}
struct Body {
    refreshed: Option<Metadata>,
    id: Option<(u64, u64)>,
    handle: Option<File>,
    bytes: Vec<u8>,
    attrs: Option<Vec<u8>>,
}
impl Short {
    fn read(&self, cache: &mut ntfs::Cache) -> Result<Body> {
        crate::control::checkpoint()?;
        let mut file = File::options()
            .read(true)
            .custom_flags(FILE_FLAG_OPEN_REPARSE_POINT)
            .open(&self.path)?;
        let mut bytes = vec![0; self.meta.len() as usize];
        let first = match file.read_exact(&mut bytes) {
            Ok(()) => links::identity(&file, &self.meta),
            Err(e) if e.kind() == std::io::ErrorKind::UnexpectedEof => Err(e.into()),
            Err(e) => return Err(e.into()),
        };
        // Размер и время из перечисления каталога могут устареть до обработки
        // группы. Повторяем чтение один раз с того же дескриптора, пока в
        // архив не попали ни заголовок, ни данные этого файла.
        let (id, refreshed) = match first {
            Ok(id) => (id, None),
            Err(error) => {
                use std::io::Seek;
                let current = file.metadata()?;
                let link = links::identity(&file, &current)?;
                if current.len() == self.meta.len()
                    && current.last_write_time() == self.meta.last_write_time()
                {
                    return Err(error);
                }
                ensure!(
                    current.len() <= MAX_SIZE
                        && current.file_attributes() & FILE_ATTRIBUTE_SPARSE_FILE == 0,
                    "input changed beyond small file limits"
                );
                file.rewind()?;
                bytes.resize(current.len() as usize, 0);
                file.read_exact(&mut bytes)?;
                ensure!(
                    links::identity(&file, &current)? == link,
                    "input changed during retry"
                );
                (link, Some(current))
            }
        };
        let attrs = cache.capture(&self.path, Some(&file))?;
        // Не удерживаем большой альтернативный поток на каждую запись группы.
        let attrs = (attrs.len() <= MAX_SIZE as usize).then_some(attrs);
        Ok(Body {
            refreshed,
            id,
            handle: if attrs.is_none() { Some(file) } else { None },
            bytes,
            attrs,
        })
    }
}

#[derive(Default)]
pub(super) struct Batch {
    items: Vec<Short>,
    bytes: u64,
}
impl Batch {
    pub(super) fn push(&mut self, path: &Path, name: &str, m: &Metadata) -> bool {
        if !m.is_file()
            || m.len() > MAX_SIZE
            || m.file_attributes() & (FILE_ATTRIBUTE_SPARSE_FILE | FILE_ATTRIBUTE_REPARSE_POINT)
                != 0
        {
            return false;
        }
        self.bytes += m.len();
        self.items.push(Short {
            path: path.to_owned(),
            name: name.to_owned(),
            meta: m.clone(),
        });
        true
    }
    pub(super) fn full(&self) -> bool {
        self.items.len() >= GROUP || self.bytes >= DATA_LIMIT
    }
    pub(super) fn flush(
        &mut self,
        w: &mut Writer,
        links: &mut links::Sources,
        cache: &mut ntfs::Cache,
    ) -> Result<()> {
        if self.items.is_empty() {
            return Ok(());
        }
        self.bytes = 0;
        let bodies = self
            .items
            .par_iter()
            .with_min_len(4)
            .map_init(ntfs::Cache::default, |cache, entry| {
                entry.read(cache).with_context(|| entry.name.clone())
            })
            .collect::<Result<Vec<_>>>()?;
        for (entry, body) in self.items.drain(..).zip(bodies) {
            let (kind, target) = links.register(body.id, &entry.name);
            let attrs = match body.attrs {
                Some(attrs) => attrs,
                None => cache.capture(&entry.path, body.handle.as_ref())?,
            };
            header_runs(
                w,
                &entry.name,
                body.refreshed.as_ref().unwrap_or(&entry.meta),
                None,
                kind,
                target,
                &attrs,
            )?;
            if target.is_none() {
                w.write_all(&body.bytes)?
            }
        }
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn queued_file_uses_stable_contents_after_resize() -> Result<()> {
        let dir = tempfile::tempdir()?;
        let path = dir.path().join("Wincmd.ini");
        std::fs::write(&path, b"start")?;
        for data in [b"updated settings".as_slice(), b"x", b""] {
            let entry = Short {
                meta: path.metadata()?,
                path: path.clone(),
                name: "Wincmd.ini".into(),
            };
            std::fs::write(&path, data)?;
            let body = entry.read(&mut ntfs::Cache::default())?;
            assert_eq!(body.bytes, data);
            assert_eq!(body.refreshed.unwrap().len(), data.len() as u64);
        }
        let entry = Short {
            meta: path.metadata()?,
            path: path.clone(),
            name: "Wincmd.ini".into(),
        };
        File::create(path)?.set_len(MAX_SIZE + 1)?;
        assert!(entry.read(&mut ntfs::Cache::default()).is_err());
        Ok(())
    }
}
