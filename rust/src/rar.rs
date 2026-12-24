//! Декодирование RAR в процессе ядра. Заголовки всех томов проверяются до
//! первой записи. Распаковка передаёт только проверенные имена общему Sink.
mod audio;
mod blake2sp;
mod classic;
mod classic_crypto;
mod classic_filters;
mod classic_lz;
mod classic_transforms;
mod early;
mod huffman;
mod large;
mod lz;
mod native;
mod output;
mod parts;
mod ppm;
mod protected;
mod rar13;
mod rar20;
pub(crate) mod small;
mod unicode;
use crate::{containers::Sink, member_meta::MemberMeta, viewer::Row};
use anyhow::{Context, Result, ensure};
use std::{
    collections::HashMap,
    io::{self, Write},
    path::Path,
};

/// Единый индекс RAR. Пароль принадлежит архиву и очищается при освобождении.
pub(crate) struct Reader {
    native: native::Archive,
    pub(crate) rows: Vec<Row>,
    details: Vec<(Vec<u8>, MemberMeta)>,
    links: HashMap<usize, u8>,
}

impl Reader {
    /// Открывает RAR из первого тома. У других контейнеров свой обработчик.
    pub(crate) fn open(src: &Path, password: Option<&[u8]>) -> Result<Option<Self>> {
        if !src
            .extension()
            .is_some_and(|e| e.eq_ignore_ascii_case("rar"))
        {
            return Ok(None);
        }
        if let Some((archive, rows, details)) = parts::open(src, password)? {
            let links = archive
                .entries
                .iter()
                .enumerate()
                .filter_map(|(i, e)| e.link.as_ref().map(|(kind, _)| (i, *kind)))
                .collect();
            return Ok(Some(Self {
                native: archive,
                rows,
                details,
                links,
            }));
        }
        anyhow::bail!("unsupported RAR variant")
    }
    /// Копирует выбранный файл без загрузки содержимого целиком в память.
    pub(crate) fn read(&self, key: &str, out: &mut dyn Write) -> Result<()> {
        let i = self
            .rows
            .iter()
            .position(|e| !e.directory && e.name == key)
            .context("missing member")?;
        ensure!(
            !self.links.contains_key(&i),
            "cannot read a RAR link as a file"
        );
        self.native.visit(&self.rows, Some(i), |_, reader| {
            io::copy(reader, out)?;
            Ok(())
        })
    }
    /// Последовательное чтение сохраняет историю Solid между записями.
    pub(crate) fn visit(self, listing: bool, sink: &mut Sink) -> Result<()> {
        if listing {
            for row in self.rows {
                println!("{}\t{}", row.size, row.name)
            }
            return Ok(());
        }
        let mut pending = crate::links::Pending::default();
        self.native.visit(&self.rows, None, |i, reader| {
            let row = &self.rows[i];
            if let Some(&kind) = self.links.get(&i) {
                let mut bytes = Vec::new();
                io::copy(&mut io::Read::take(reader, 65537), &mut bytes)?;
                ensure!(bytes.len() <= 65536, "oversize RAR link");
                let target = String::from_utf8(bytes)?.replace('\\', "/");
                if kind == 4 {
                    ensure!(crate::links::safe(&row.name, &target), "unsafe RAR link");
                }
                if kind == 4 && sink.forwarding() {
                    return sink.link(
                        &row.name,
                        target.len() as u64,
                        self.details[i].1,
                        &mut target.as_bytes(),
                    );
                }
                let root = sink.link_root()?;
                pending.add(row.name.clone(), kind, target, root.is_some())?;
                if let Some(root) = root {
                    std::fs::create_dir_all(
                        root.join(&row.name)
                            .parent()
                            .context("missing link parent")?,
                    )?;
                }
                return Ok(());
            }
            if !row.directory && !self.links.is_empty() {
                pending.primary(&row.name)?;
            }
            sink.entry(
                &row.name,
                row.directory,
                row.size,
                self.details[i].1,
                reader,
            )
        })?;
        if !self.links.is_empty()
            && !sink.forwarding()
            && let Some(root) = sink.link_root()?
        {
            pending.restore(root)?;
        }
        Ok(())
    }
}
