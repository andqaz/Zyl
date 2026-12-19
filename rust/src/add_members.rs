//! Добавление дерева в новый ZIP или 7z из команд графических клиентов.
//! Для 7z последовательно переносит старые записи и дописывает новые.
//! Подмена исходника, коллизия типов или ошибка пароля отменяют публикацию.
use crate::{
    containers::{self, Format, format},
    member_meta::MemberMeta,
    repack,
};
use anyhow::{Result, ensure};
use std::{collections::HashMap, fs::File, path::Path};

/// Создаёт dest на основе src и dir. Существующие файлы 7z имеют приоритет.
/// Пароль передаётся читателю и писателю 7z. Исходный архив не изменяется.
pub fn add_members(src: &Path, dir: &Path, dest: &Path, password: Option<&[u8]>) -> Result<()> {
    let kind = format(src)?;
    let parent = crate::parent(dest)?;
    ensure!(kind == format(dest)? && dir.symlink_metadata()?.is_dir() && !dest.try_exists()?);
    ensure!(
        !parent.canonicalize()?.starts_with(dir.canonicalize()?),
        "output inside source"
    );
    if kind == Format::Zip && password.is_none() {
        return crate::zip_update::add(src, dir, dest);
    }
    ensure!(
        kind == Format::Seven && password.is_none_or(|p| !p.is_empty()),
        "invalid format or password"
    );
    let before = crate::checksums::hash(src, "sha256")?;
    let workspace = crate::workspace::Workspace::start(parent)?;
    let mut temp = tempfile::NamedTempFile::new_in(workspace.path())?;
    let mut writer = containers::seven_writer(temp.as_file_mut(), 5, password)?;
    let mut names = HashMap::new();
    repack::visit(src, password, |name, folder, size, meta, reader| {
        for (i, _) in name.match_indices('/') {
            names.insert(name[..i].to_lowercase(), (name[..i].to_owned(), true));
        }
        names.insert(name.to_lowercase(), (name.to_owned(), folder));
        repack::push_seven(&mut writer, name, folder, size, meta, reader)
    })?;
    crate::pack::walk(dir, &mut |path, name, meta, up| {
        if up {
            return Ok(());
        }
        let key = name.to_lowercase();
        if let Some((original, folder)) = names.get(&key) {
            ensure!(original == name, "ambiguous archive name: {name}");
            ensure!(*folder == meta.is_dir(), "conflicting member type: {name}");
            return Ok(());
        }
        names.insert(key, (name.to_owned(), meta.is_dir()));
        let stamp = MemberMeta::local(meta);
        if meta.is_dir() {
            return repack::push_seven(&mut writer, name, true, 0, stamp, &mut std::io::empty());
        }
        let mut file = File::open(path)?;
        repack::push_seven(&mut writer, name, false, meta.len(), stamp, &mut file)?;
        let after = file.metadata()?;
        ensure!(
            after.len() == meta.len() && after.modified()? == meta.modified()?,
            "source changed"
        );
        Ok(())
    })?;
    writer.finish()?.sync_all()?;
    containers::extract(Format::Seven, temp.reopen()?, None, false, password)?;
    ensure!(
        before == crate::checksums::hash(src, "sha256")?,
        "archive changed"
    );
    temp.persist_noclobber(dest)?;
    Ok(())
}
