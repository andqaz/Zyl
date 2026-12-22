//! Публикация проверенного дерева AppKit и GTK. На каждом уровне уже
//! существующего каталога используем открытый дескриптор без перехода по ссылкам.
use anyhow::{Context, Result, bail, ensure};
use rustix::{
    fs::{self, AtFlags, CWD, Mode, OFlags, RenameFlags},
    io::Errno,
};
use std::{
    fs::{File, Metadata},
    os::fd::OwnedFd,
    os::unix::fs::MetadataExt,
    path::{Path, PathBuf},
};

const DIRECTORY: OFlags = OFlags::RDONLY
    .union(OFlags::DIRECTORY)
    .union(OFlags::NOFOLLOW)
    .union(OFlags::CLOEXEC);
struct Merge {
    archive: Metadata,
    policy: String,
}
fn move_new(path: &Path, dir: &OwnedFd, name: &str) -> Result<bool> {
    match fs::renameat_with(CWD, path, dir, name, RenameFlags::NOREPLACE) {
        Ok(()) => Ok(true),
        Err(Errno::EXIST) => Ok(false),
        Err(e) => Err(e.into()),
    }
}
impl Merge {
    fn file(&mut self, path: &Path, dir: &OwnedFd, relative: &Path, name: &str) -> Result<()> {
        if move_new(path, dir, name)? {
            return Ok(());
        }
        let mut action = self.policy.clone();
        if action.is_empty() || action == "ConflictAsk" {
            action = crate::control::conflict(relative)?;
            if let Some(all) = action.strip_suffix(" ALL") {
                self.policy = all.to_owned();
                action = self.policy.clone();
            }
        }
        crate::control::checkpoint()?;
        match action.as_str() {
            "ConflictSkip" => return Ok(()),
            "ConflictReplace" => {
                let old = fs::statat(dir, name, AtFlags::SYMLINK_NOFOLLOW)?;
                if old.st_dev as u64 != self.archive.dev()
                    || old.st_ino as u64 != self.archive.ino()
                {
                    fs::renameat(CWD, path, dir, name)?;
                    return Ok(());
                }
            }
            "ConflictBoth" => {}
            _ => bail!("cancelled"),
        }
        let (stem, ext) = name
            .rfind('.')
            .filter(|n| *n != 0)
            .map_or((name, ""), |at| name.split_at(at));
        for i in 2..=100001 {
            crate::control::checkpoint()?;
            if move_new(path, dir, &format!("{stem} ({i}){ext}"))? {
                return Ok(());
            }
        }
        bail!("no free name")
    }
    fn directory(&mut self, tree: &Path, dir: &OwnedFd, relative: &Path) -> Result<()> {
        for item in std::fs::read_dir(tree)? {
            crate::control::checkpoint()?;
            let item = item?;
            let name = item.file_name();
            let name = name.to_str().context("entry name")?;
            crate::validate(name)?;
            let child = relative.join(name);
            let path = item.path();
            let kind = item.file_type()?;
            if kind.is_dir() {
                if move_new(&path, dir, name)? {
                    continue;
                }
                let sub = fs::openat(dir, name, DIRECTORY, Mode::empty())?;
                self.directory(&path, &sub, &child)?;
            } else {
                ensure!(kind.is_file(), "special file in existing directory");
                self.file(&path, dir, &child, name)?;
            }
        }
        Ok(())
    }
}

fn export_parent(plan: &Path) -> Result<PathBuf> {
    let rows: Vec<super::Member> = serde_json::from_reader(File::open(plan)?)?;
    let mut parent = None;
    for row in rows {
        let name = row.name.trim_end_matches('/');
        for part in name.split('/') {
            crate::validate(part)?
        }
        let dir = Path::new(name).parent().context("empty selection")?;
        ensure!(
            parent.get_or_insert_with(|| dir.to_owned()) == dir,
            "mixed export folders"
        );
    }
    parent.context("empty export")
}

// Автоматическое раскрытие возможно только для одной цепочки каталогов.
// Символические ссылки и пустые папки считаются самостоятельными записями.
fn sole_file(root: &Path) -> Result<Option<PathBuf>> {
    let mut dir = root.to_owned();
    loop {
        let mut entries = std::fs::read_dir(&dir)?;
        let Some(entry) = entries.next().transpose()? else {
            return Ok(None);
        };
        if entries.next().transpose()?.is_some() {
            return Ok(None);
        }
        let kind = entry.file_type()?;
        if kind.is_file() {
            return Ok(Some(dir));
        }
        if !kind.is_dir() {
            return Ok(None);
        }
        dir = entry.path();
    }
}

/// Извлекает архив или выборку для оконного клиента. До завершения проверки
/// целевые файлы не затрагиваются. При отмене слияния уже перенесённые файлы остаются.
pub fn extract(
    src: &Path,
    dest: &Path,
    selection: Option<(&Path, bool)>,
    password: Option<&[u8]>,
) -> Result<()> {
    let parent = crate::parent(dest)?;
    let ws = crate::workspace::Workspace::start(parent)?;
    let staging = tempfile::tempdir_in(ws.path())?;
    let mut tree = staging.path().join("files");
    let mut target = dest.to_owned();
    if let Some((plan, export)) = selection {
        super::selection(src, &tree, plan, password)?;
        if export {
            tree.push(export_parent(plan)?);
            crate::publish::directory(&tree, dest, false, false)?;
            return Ok(());
        }
    } else {
        if std::env::var("ZYL_PORTABLE_METADATA").is_ok_and(|v| v == "Enabled")
            && src
                .extension()
                .is_some_and(|s| s.eq_ignore_ascii_case("zyl"))
        {
            crate::extract_metadata(src, &tree, password, false)?;
        } else {
            crate::classic_links::interactive(|| crate::unpack(src, Some(&tree), false, password))?;
        }
        let smart = !std::env::var("ZYL_ROOT").is_ok_and(|s| s == "UseArchiveName");
        if let Some(folder) = sole_file(&tree)?.filter(|_| smart) {
            tree = folder;
            target = parent.to_owned();
        } else if dest.file_name() == src.file_stem()
            && dest
                .extension()
                .is_some_and(|s| s.eq_ignore_ascii_case("tar") || s.eq_ignore_ascii_case("deb"))
        {
            let stem = dest.file_stem().context("empty destination")?;
            crate::validate(stem.to_str().context("destination encoding")?)?;
            crate::publish::directory(&tree, &parent.join(stem), true, true)?;
            return Ok(());
        } else if smart {
            let mut items = std::fs::read_dir(&tree)?;
            if let Some(item) = items.next().transpose()?
                && items.next().transpose()?.is_none()
                && item.file_type()?.is_dir()
                && crate::publish::can_promote(&item.path())?
            {
                tree = item.path();
                target = parent.join(item.file_name());
            }
        }
    }
    println!("ZYL_STATE FINAL");
    crate::control::checkpoint()?;
    match target.symlink_metadata() {
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
            crate::publish::directory(&tree, &target, false, false)?;
        }
        Err(e) => return Err(e.into()),
        Ok(m) if m.is_file() && selection.is_none() => {
            crate::publish::directory(&tree, &target, true, true)?;
        }
        Ok(m) => {
            ensure!(m.is_dir(), "invalid destination");
            let dir = fs::open(&target, DIRECTORY, Mode::empty())?;
            let mut merge = Merge {
                archive: src.metadata()?,
                policy: std::env::var("ZYL_CONFLICT").unwrap_or_default(),
            };
            merge.directory(&tree, &dir, Path::new(""))?;
        }
    }
    Ok(())
}
