//! Пакетные изменения GTK и AppKit. Сборка плана и проверка результата
//! выполняются на томе архива до атомарной замены исходного файла.
use super::{Change, Item, Source, Tree, modify, parents};
use crate::{control, pack};
use anyhow::{Context, Result, ensure};
use std::{
    fs::{self, File},
    path::Path,
};
use tempfile::TempDir;

fn plan(path: &Path) -> Result<Vec<Change>> {
    let file = File::open(path)?;
    ensure!(file.metadata()?.len() <= 64 << 20, "plan too large");
    let rows: Vec<Change> = serde_json::from_reader(std::io::BufReader::new(file))?;
    ensure!(!rows.is_empty(), "empty plan");
    Ok(rows)
}

fn materialize(tree: Tree, root: &Path, filter_links: bool) -> Result<()> {
    #[cfg(unix)]
    let mut links = crate::classic_links::PackLinks::default();
    #[cfg(not(unix))]
    let _ = filter_links;
    for (key, item) in tree {
        control::checkpoint()?;
        let Source::Local(from, meta) = item.src else {
            anyhow::bail!("missing source")
        };
        let to = root.join(&key);
        #[cfg(unix)]
        if meta.is_symlink() {
            let target = if filter_links {
                // Корень каждого выбранного каталога ограничивает область ссылки.
                let relative = key.split_once('/').map_or(key.as_str(), |(_, tail)| tail);
                let Some(dest) = links.resolve(&from, relative)? else {
                    continue;
                };
                dest
            } else {
                crate::classic_links::target(&from, &key)?
            };
            std::os::unix::fs::symlink(target, to)?;
            continue;
        }
        if item.dir {
            fs::create_dir(to)?;
        } else {
            ensure!(from.symlink_metadata()?.is_file(), "invalid input");
            if fs::hard_link(&from, &to).is_err() {
                let mut out = File::create_new(&to)?;
                ensure!(
                    std::io::copy(&mut File::open(&from)?, &mut out)? == meta.len(),
                    "short copy"
                );
                out.set_modified(meta.modified()?)?;
            }
            let after = to.symlink_metadata()?;
            ensure!(
                after.is_file()
                    && meta.len() == after.len()
                    && meta.modified()? == from.metadata()?.modified()?,
                "changed input"
            )
        }
    }
    #[cfg(unix)]
    links.report();
    Ok(())
}

/// Объединяет выбранные источники под именами из плана. Возвращённый
/// каталог принадлежит вызывающему заданию и удаляется после упаковки.
pub fn selection(manifest: &Path, dest: &Path) -> Result<TempDir> {
    let mut changes = plan(manifest)?;
    let parent = crate::parent(dest)?.canonicalize()?;
    let mut tree = Tree::new();
    for c in &mut changes {
        crate::validate(&c.name)?;
        let src = Path::new(&c.target);
        ensure!(
            src.is_absolute() && !parent.starts_with(src.canonicalize()?),
            "invalid selection"
        );
        c.op = "add".into();
        #[cfg(unix)]
        if src.symlink_metadata()?.is_dir() {
            let (name, root) = (&c.name, src);
            let mut insert = |key: String, path: &Path, meta: &std::fs::Metadata| -> Result<()> {
                ensure!(
                    tree.insert(
                        key,
                        Item {
                            dir: meta.is_dir(),
                            src: Source::Local(path.to_owned(), meta.clone())
                        }
                    )
                    .is_none(),
                    "duplicate input"
                );
                Ok(())
            };
            insert(name.clone(), root, &root.symlink_metadata()?)?;
            pack::walk_container(root, &mut |path, rel, meta, end| {
                if !end {
                    insert(format!("{name}/{rel}"), path, meta)?;
                }
                Ok(())
            })?;
            continue;
        }
        modify(&mut tree, c, &parent)?;
    }
    let temp = tempfile::tempdir_in(parent)?;
    let filter = dest
        .extension()
        .and_then(|s| s.to_str())
        .is_some_and(|s| s.eq_ignore_ascii_case("zip") || s.eq_ignore_ascii_case("7z"));
    materialize(tree, temp.path(), filter)?;
    Ok(temp)
}

/// Собирает отдельный проверенный кандидат ZIP/7z по плану WinUI.
/// Исходник остаётся под блокировкой клиента до публикации.
pub fn candidate(
    src: &Path,
    out: &Path,
    manifest: &Path,
    level: i32,
    password: Option<&[u8]>,
) -> Result<()> {
    use crate::containers::{Format, format};
    ensure!(
        matches!(format(src)?, Format::Seven | Format::Zip)
            && format(src)? == format(out)?
            && !out.try_exists()?
    );
    let changes = plan(manifest)?;
    let ws = crate::workspace::Workspace::start(crate::parent(out)?)?;
    let temp = tempfile::tempdir_in(ws.path())?;
    let dest = temp
        .path()
        .join(out.file_name().context("missing archive name")?);
    rebuild(src, &dest, &changes, level, password)?;
    crate::publish::directory(&dest, out, false, false)?;
    Ok(())
}

fn rebuild(
    src: &Path,
    out: &Path,
    changes: &[Change],
    level: i32,
    password: Option<&[u8]>,
) -> Result<()> {
    let temp = tempfile::tempdir_in(crate::parent(out)?)?;
    let root = temp.path();
    let input = root.join("input");
    crate::unpack(src, Some(&input), false, password)?;
    let mut tree = Tree::new();
    pack::walk(&input, &mut |path, name, m, up| {
        if !up {
            tree.insert(
                name.to_owned(),
                Item {
                    dir: m.is_dir(),
                    src: Source::Local(path.to_owned(), m.clone()),
                },
            );
        }
        Ok(())
    })?;
    File::create_new(root.join("blank"))?;
    fs::create_dir(root.join("folder"))?;
    for c in changes {
        modify(&mut tree, c, root)?;
    }
    parents(&mut tree, &root.join("folder"))?;
    let files = root.join("files");
    fs::create_dir(&files)?;
    materialize(tree, &files, false)?;
    crate::pack(&files, out, level, password)?;
    crate::unpack(out, None, false, password)
}

/// Применяет план к обычному файлу без побочных томов. При ошибке,
/// изменении исходника или отмене оставляет архив на месте.
pub fn batch(src: &Path, manifest: &Path, level: i32, password: Option<&[u8]>) -> Result<()> {
    let meta = src.symlink_metadata()?;
    ensure!(
        meta.is_file() && !meta.permissions().readonly(),
        "read-only input"
    );
    let kind = crate::containers::format(src)?;
    let changes = plan(manifest)?;
    #[cfg(unix)]
    crate::progress::report("", meta.len().saturating_mul(35) / 100);
    let ws = crate::workspace::Workspace::start(crate::parent(src)?)?;
    let staging = tempfile::tempdir_in(ws.path())?;
    let candidate = staging
        .path()
        .join(src.file_name().context("missing name")?);
    if kind == crate::containers::Format::Zyl {
        super::apply(src, &candidate, &changes, password)?;
    } else {
        rebuild(src, &candidate, &changes, level, password)?;
    }
    File::options().write(true).open(&candidate)?.sync_all()?;
    fs::set_permissions(&candidate, meta.permissions())?;
    let current = src.symlink_metadata()?;
    #[cfg(unix)]
    {
        use std::os::unix::fs::MetadataExt;
        ensure!(
            (meta.dev(), meta.ino(), meta.ctime(), meta.ctime_nsec())
                == (
                    current.dev(),
                    current.ino(),
                    current.ctime(),
                    current.ctime_nsec()
                ),
            "archive replaced"
        )
    }
    ensure!(
        current.is_file()
            && meta.len() == current.len()
            && meta.modified()? == current.modified()?,
        "archive changed"
    );
    control::checkpoint()?;
    fs::rename(candidate, src)?;
    Ok(())
}
