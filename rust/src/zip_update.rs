//! Обновление ZIP копирует неизменённые записи без повторного сжатия.
//! Изменённые источники сверяются при записи, исходный архив не перезаписывается.
use crate::zip_plan::{self, ADD, Changes, DELETE, REPLACE};
use anyhow::{Result, ensure};
use sha2::{Digest, Sha256};
use std::{
    collections::{BTreeMap, HashSet},
    fs::File,
    io::Write,
    path::{Path, PathBuf},
};
use zip::{ZipArchive, ZipWriter, write::SimpleFileOptions};
struct Input {
    path: PathBuf,
    hash: Option<[u8; 32]>,
    op: u8,
}
type Files = BTreeMap<String, Input>;
/// Создаёт ZIP с выбранными правками. Любое расхождение отменяет публикацию.
pub fn update(src: &Path, dir: &Path, plan: &Path, choice: &Path, dest: &Path) -> Result<()> {
    let hash = crate::checksums::hash(src, "sha256")?;
    let changes = zip_plan::selected(plan, choice, &hash)?;
    let mut files = Files::new();
    for (name, (op, _)) in &changes {
        if *op == DELETE {
            files.insert(
                name.clone(),
                Input {
                    path: PathBuf::new(),
                    hash: None,
                    op: DELETE,
                },
            );
        }
    }
    collect(dir, &mut files, Some(&changes))?;
    ensure!(changes.len() == files.len(), "selected file missing");
    rewrite(src, dest, &hash, files)
}
fn collect(dir: &Path, files: &mut Files, changes: Option<&Changes>) -> Result<()> {
    ensure!(dir.is_dir());
    crate::pack::walk(dir, &mut |path, name, m, _| {
        if !m.is_file() {
            return Ok(());
        }
        let (op, hash) = if let Some(c) = changes {
            let Some((op, sum)) = c.get(name) else {
                return Ok(());
            };
            ensure!(*op != DELETE, "deleted file reappeared");
            (*op, Some(*sum))
        } else {
            (ADD, None)
        };
        files.insert(
            name.to_owned(),
            Input {
                path: path.to_owned(),
                hash,
                op,
            },
        );
        Ok(())
    })
}
/// Добавляет файлы дерева в новый ZIP с отклонением конфликтов имён.
pub fn add(src: &Path, dir: &Path, dest: &Path) -> Result<()> {
    let mut files = Files::new();
    collect(dir, &mut files, None)?;
    rewrite(src, dest, &crate::checksums::hash(src, "sha256")?, files)
}
/// Заменяет единственный существующий файл ZIP.
pub fn replace(src: &Path, key: &str, input: &Path, dest: &Path) -> Result<()> {
    let mut files = Files::new();
    files.insert(
        key.to_owned(),
        Input {
            path: input.to_owned(),
            hash: None,
            op: REPLACE,
        },
    );
    rewrite(src, dest, &crate::checksums::hash(src, "sha256")?, files)
}
fn rewrite(src: &Path, dest: &Path, hash: &str, mut files: Files) -> Result<()> {
    ensure!(!dest.try_exists()?);
    let workspace = crate::workspace::Workspace::start(crate::parent(dest)?)?;
    let mut tmp = tempfile::NamedTempFile::new_in(workspace.path())?;
    let mut old = ZipArchive::new(File::open(src)?)?;
    let encoding = crate::zip_names::Names::detect(&mut old)?;
    let mut new = ZipWriter::new(tmp.as_file_mut());
    let mut names = HashSet::new();
    for i in 0..old.len() {
        let e = old.by_index_raw(i)?;
        ensure!(!e.is_symlink() && !e.encrypted(), "unsupported ZIP member");
        let decoded = encoding.name(e.name_raw(), e.name())?;
        let name = decoded.trim_end_matches('/');
        for part in name.split('/') {
            crate::validate(part)?
        }
        ensure!(names.insert(name.to_owned()), "duplicate path");
        if let Some(change) = files.get(name) {
            ensure!(change.op != ADD && !e.is_dir(), "name conflict");
            if change.op == DELETE {
                files.remove(name);
            }
        } else {
            new.raw_copy_file_rename(e, decoded)?
        }
    }
    for (name, input) in files {
        ensure!(
            input.op == ADD || input.op == REPLACE && names.contains(&name),
            "missing entry"
        );
        ensure!(input.path.symlink_metadata()?.is_file());
        let mut source = File::open(&input.path)?;
        let meta = source.metadata()?;
        new.start_file(
            &name,
            crate::member_meta::MemberMeta::local(&meta)
                .zip_options(SimpleFileOptions::default())
                .large_file(meta.len() >= u32::MAX as u64),
        )?;
        let mut h = Sha256::new();
        let mut buf = [0; 65536];
        loop {
            let n = std::io::Read::read(&mut source, &mut buf)?;
            if n == 0 {
                break;
            }
            h.update(&buf[..n]);
            new.write_all(&buf[..n])?
        }
        ensure!(
            source.metadata()?.modified()? == meta.modified()?
                && input.hash.is_none_or(|sum| h.finalize()[..] == sum),
            "source changed: {name}"
        );
    }
    new.finish()?.sync_all()?;
    ensure!(
        crate::checksums::hash(src, "sha256")? == hash,
        "archive changed"
    );
    crate::zip_io::extract(tmp.reopen()?, None, false, None)?;
    tmp.persist_noclobber(dest)?;
    Ok(())
}
