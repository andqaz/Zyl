//! Редактирование снимка без распаковки исходных данных на диск.
//! В плане хранятся логические диапазоны, а не содержимое файлов. Перезапись
//! заголовков сохраняет исходные атрибуты и разреженные диапазоны.
mod batch;
use crate::{pack, random, seal, unpack, validate};
use anyhow::{Context, Result, bail, ensure};
pub use batch::{batch, candidate, selection};
use byteorder::{ByteOrder, LittleEndian as Le};
use serde::Deserialize;
use std::{
    collections::BTreeMap,
    fs::{self, File, Metadata},
    io::{self, Read, Seek, Write},
    ops::Range,
    path::{Path, PathBuf},
};
/// Одна операция SDK. Для импорта target обозначает абсолютный путь локального источника.
#[derive(Clone, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Change {
    #[cfg_attr(unix, serde(default))]
    #[serde(alias = "Op")]
    /// Requested edit operation.
    pub op: String,
    #[serde(alias = "Name")]
    /// Path within the source archive.
    pub name: String,
    #[serde(default, alias = "Target", deserialize_with = "optional_target")]
    /// Destination or local import path, depending on the operation.
    pub target: String,
}
// .NET передаёт null для операций без пути назначения.
fn optional_target<'de, D: serde::Deserializer<'de>>(
    d: D,
) -> std::result::Result<String, D::Error> {
    Ok(Option::<String>::deserialize(d)?.unwrap_or_default())
}
#[derive(Clone)]
enum Source {
    Archive(Range<u64>),
    Local(PathBuf, Metadata),
}
#[derive(Clone)]
struct Item {
    dir: bool,
    src: Source,
}
type Tree = BTreeMap<String, Item>;
fn check(name: &str) -> Result<()> {
    ensure!(name.len() <= 65535 && name.split('/').count() <= 512);
    for p in name.split('/') {
        validate(p)?
    }
    Ok(())
}
fn modify(tree: &mut Tree, c: &Change, empty: &Path) -> Result<()> {
    check(&c.name)?;
    let path = Path::new(&c.target);
    match c.op.as_str() {
        "rename" | "copy" | "delete" => {
            ensure!(tree.contains_key(&c.name), "missing entry");
            let prefix = format!("{}/", c.name);
            let remove = c.op == "delete";
            if !remove {
                check(&c.target)?;
                ensure!(
                    c.name != c.target
                        && !c.target.starts_with(&prefix)
                        && !tree.contains_key(&c.target),
                    "invalid destination"
                )
            }
            let mut keys = vec![c.name.clone()];
            keys.extend(
                tree.range(prefix.clone()..)
                    .take_while(|(k, _)| k.starts_with(&prefix))
                    .map(|(k, _)| k.clone()),
            );
            for key in keys {
                let item = if c.op == "copy" {
                    tree[&key].clone()
                } else {
                    tree.remove(&key).context("missing entry")?
                };
                if !remove {
                    let new = format!("{}{}", c.target, &key[c.name.len()..]);
                    check(&new)?;
                    ensure!(tree.insert(new, item).is_none(), "name conflict")
                }
            }
        }
        "file" | "folder" | "add" | "replace" | "merge" => {
            let src = match c.op.as_str() {
                "file" => empty.join("blank"),
                "folder" => empty.join("folder"),
                _ => {
                    ensure!(path.is_absolute());
                    path.to_owned()
                }
            };
            let mut insert = |name: String, p: &Path, m: &Metadata| -> Result<()> {
                check(&name)?;
                ensure!(m.is_file() || m.is_dir());
                if let Some(old) = tree.get(&name) {
                    if old.dir && m.is_dir() && c.op == "merge" {
                        return Ok(());
                    }
                    ensure!(
                        !old.dir && m.is_file() && matches!(c.op.as_str(), "replace" | "merge"),
                        "entry exists"
                    )
                } else {
                    ensure!(c.op != "replace", "missing entry")
                }
                tree.insert(
                    name,
                    Item {
                        dir: m.is_dir(),
                        src: Source::Local(p.to_owned(), m.clone()),
                    },
                );
                Ok(())
            };
            let m = fs::symlink_metadata(&src)?;
            insert(c.name.clone(), &src, &m)?;
            if m.is_dir() {
                pack::walk(&src, &mut |p, rel, meta, end| {
                    if !end {
                        insert(format!("{}/{rel}", c.name), p, meta)?
                    }
                    Ok(())
                })?
            }
        }
        _ => bail!("unsupported change"),
    }
    ensure!(tree.len() <= 10_000_000);
    Ok(())
}
fn parents(tree: &mut Tree, dir: &Path) -> Result<()> {
    let blank = Item {
        dir: true,
        src: Source::Local(dir.to_owned(), fs::metadata(dir)?),
    };
    for path in tree.keys().cloned().collect::<Vec<_>>() {
        for (i, _) in path.rmatch_indices('/') {
            let parent = &path[..i];
            if let Some(old) = tree.get(parent) {
                ensure!(old.dir, "expected directory");
                break;
            }
            tree.insert(parent.to_owned(), blank.clone());
        }
    }
    Ok(())
}
fn emit<R: Read + Seek>(
    tree: &Tree,
    source: &mut random::Indexed<R>,
    w: &mut pack::Writer,
) -> Result<()> {
    let mut items = tree.iter().collect::<Vec<_>>();
    items.sort_unstable_by(|a, b| a.0.split('/').cmp(b.0.split('/')));
    let mut stack: Vec<&str> = vec![];
    let mut snapshot = pack::Snapshot::default();
    for (path, item) in items {
        let parent = path.rsplit_once('/').map(|v| v.0);
        while stack.last().copied() != parent {
            stack.pop().context("missing parent")?;
            w.write_all(&[3])?
        }
        match &item.src {
            Source::Archive(range) => {
                source.pos = range.start;
                let mut h = [0; 25];
                source.read_exact(&mut h)?;
                ensure!(
                    if item.dir {
                        h[0] == 2
                    } else {
                        matches!(h[0], 1 | 4..=10)
                    },
                    "unsupported linked entry"
                );
                if !item.dir {
                    w.mark(path)?
                }
                source.pos += Le::read_u16(&h[19..]) as u64;
                let name = path.rsplit('/').next().context("name")?;
                Le::write_u16(&mut h[19..], name.len() as u16);
                w.write_all(&h)?;
                w.write_all(name.as_bytes())?;
                let size = range.end.checked_sub(source.pos).context("invalid span")?;
                ensure!(io::copy(&mut source.take(size), w)? == size);
            }
            Source::Local(p, m) => {
                let current = fs::symlink_metadata(p)?;
                ensure!(
                    current.file_type() == m.file_type()
                        && current.modified()? == m.modified()?
                        && current.len() == m.len(),
                    "changed import"
                );
                snapshot.append(w, p, path, m)?;
            }
        }
        if item.dir {
            stack.push(path)
        }
    }
    for _ in stack {
        w.write_all(&[3])?
    }
    Ok(())
}
/// Записывает новую проверенную версию ZYL. Пустой план удаляет плотные кодеки.
/// Для защищённого входа сохраняет пароль и создаёт свежую случайную соль.
pub fn apply(src: &Path, dest: &Path, changes: &[Change], pw: Option<&[u8]>) -> Result<()> {
    ensure!(
        [src, dest]
            .iter()
            .all(|p| p.extension().is_some_and(|s| s.eq_ignore_ascii_case("zyl")))
    );
    let mut rec = src.as_os_str().to_owned();
    rec.push(".rec");
    ensure!(
        changes.is_empty() || !Path::new(&rec).try_exists()?,
        "recovery set is read-only"
    );
    let mut tree = Tree::new();
    let mut file = File::open(src)?;
    let input = |f: File| -> Result<Box<dyn seal::Source>> {
        if let Some(p) = pw {
            seal::open(f, p)
        } else {
            Ok(Box::new(f))
        }
    };
    unpack::visit(input(file.try_clone()?)?, None, |name, _, dir, _, range| {
        tree.insert(
            name.to_owned(),
            Item {
                dir,
                src: Source::Archive(range),
            },
        );
        Ok(false)
    })?;
    file.rewind()?;
    let (mut indexed, _) = random::open(input(file)?, None)?;
    let dir = crate::parent(dest)?;
    let staging = tempfile::tempdir_in(dir)?;
    File::create_new(staging.path().join("blank"))?;
    let folder = staging.path().join("folder");
    fs::create_dir(&folder)?;
    for c in changes {
        modify(&mut tree, c, staging.path())?
    }
    parents(&mut tree, &folder)?;
    let mut tmp = tempfile::NamedTempFile::new_in(dir)?;
    let mut build =
        |w: &mut dyn Write| pack::stream(w, 5, false, |writer| emit(&tree, &mut indexed, writer));
    if let Some(p) = pw {
        seal::write(tmp.as_file_mut(), p, build)?
    } else {
        build(tmp.as_file_mut())?
    }
    tmp.as_file().sync_all()?;
    unpack::read(input(tmp.reopen()?)?, None, false)?;
    tmp.persist_noclobber(dest)?;
    Ok(())
}
