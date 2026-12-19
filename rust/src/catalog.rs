//! Каталог для SDK и выборочное извлечение с обязательной проверкой всего потока.
use anyhow::{Result, ensure};
use std::{collections::HashSet, fs::File, io::Read, path::Path};
use time::{OffsetDateTime, format_description::well_known::Rfc3339};
pub(crate) fn open(path: &Path, password: Option<&[u8]>) -> Result<Box<dyn Read>> {
    let input: Box<dyn crate::seal::Source> = if path.extension().is_some_and(|s| s == "001") {
        Box::new(crate::volumes::Series::open(path)?)
    } else {
        Box::new(File::open(path)?)
    };
    if let Some(pw) = password {
        Ok(crate::seal::open(input, pw)?)
    } else {
        Ok(input)
    }
}
/// Сериализуемое описание записи. Время возвращается в UTC.
#[derive(serde::Serialize)]
pub struct Entry {
    /// Relative archive path.
    pub path: String,
    /// Uncompressed length in bytes.
    pub size: u64,
    /// True for a directory.
    pub directory: bool,
    /// Modification time in RFC 3339 format.
    pub modified: String,
    /// True for a protected archive.
    pub encrypted: bool,
    #[serde(skip_serializing_if = "Option::is_none")]
    /// Special entry type, absent for regular files and directories.
    pub special: Option<&'static str>,
}
/// Собирает список для SDK только после проверки имён, индекса и итоговой суммы.
pub fn list(path: &Path, password: Option<&[u8]>) -> Result<Vec<Entry>> {
    let mut entries = vec![];
    visit(path, password, |e| {
        entries.push(e);
        Ok(())
    })?;
    Ok(entries)
}
/// Streams entries to the visitor. A callback failure stops the scan.
/// Only a successful return confirms the final checksum and index.
pub fn visit(
    path: &Path,
    password: Option<&[u8]>,
    mut visitor: impl FnMut(Entry) -> Result<()>,
) -> Result<()> {
    crate::unpack::visit_records(
        open(path, password)?,
        None,
        |name, size, directory, time, _, kind| {
            let special = match kind {
                4 => Some("symlink"),
                5 => Some("hardlink"),
                6 => Some("fifo"),
                7 => Some("socket"),
                8 => Some("block-device"),
                9 => Some("char-device"),
                _ => None,
            };
            let modified = OffsetDateTime::from(time).format(&Rfc3339)?;
            visitor(Entry {
                path: name.to_owned(),
                size,
                directory,
                modified,
                special,
                encrypted: password.is_some(),
            })?;
            Ok(false)
        },
    )?;
    Ok(())
}
/// Публикует только выбранные файлы с родителями или полные поддеревья.
/// Если любой запрошенный путь отсутствует, каталог не создаётся.
pub fn extract(path: &Path, dest: &Path, names: &[String], password: Option<&[u8]>) -> Result<()> {
    if names.is_empty() {
        return crate::unpack(path, Some(dest), false, password);
    }
    ensure!(!dest.try_exists()?, "destination exists");
    let tmp = tempfile::tempdir_in(crate::parent(dest)?)?;
    let mut requested = HashSet::new();
    let mut parents = HashSet::new();
    for name in names {
        let name = name.trim_end_matches('/');
        for part in name.split('/') {
            crate::validate(part)?
        }
        requested.insert(name);
        for (i, _) in name.match_indices('/') {
            parents.insert(&name[..i]);
        }
    }
    let mut remaining = requested.clone();
    crate::unpack::visit(
        open(path, password)?,
        Some(tmp.path()),
        |name, _, dir, _, _| {
            let direct = remaining.remove(name);
            Ok(direct
                || dir && parents.contains(name)
                || name
                    .match_indices('/')
                    .any(|(i, _)| requested.contains(&name[..i])))
        },
    )?;
    ensure!(
        remaining.is_empty(),
        std::io::Error::new(std::io::ErrorKind::NotFound, "missing selection")
    );
    ensure!(
        !dest.try_exists()?,
        std::io::Error::from(std::io::ErrorKind::AlreadyExists)
    );
    crate::publish::directory(tmp.path(), dest, false, false)?;
    Ok(())
}
