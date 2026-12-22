//! Диспетчер RAR, CAB и образов. Общий контроль имён и лимитов при чтении.
use crate::image::compat::decode;
use crate::{containers::Sink, viewer::Row};
use anyhow::{Context, Result, bail, ensure};
use std::{
    collections::HashSet,
    io::{self, Read, Write},
    path::Path,
};
pub(crate) fn handles(path: &Path) -> bool {
    matches!(
        path.extension()
            .and_then(|s| s.to_str())
            .unwrap_or_default()
            .to_ascii_lowercase()
            .as_str(),
        "rar" | "cab" | "iso" | "img" | "wim" | "dmg"
    )
}
enum Native {
    Rar(Box<crate::rar::Reader>),
    Cabinet(crate::cab::Cabinet),
    Image(crate::image::Image),
}
impl Native {
    fn open(src: &Path, password: Option<&[u8]>) -> Result<Option<Self>> {
        let ext = src
            .extension()
            .and_then(|s| s.to_str())
            .unwrap_or_default()
            .to_ascii_lowercase();
        Ok(match ext.as_str() {
            "rar" => crate::rar::Reader::open(src, password)?
                .map(Box::new)
                .map(Self::Rar),
            "wim" => crate::image::wim::open(src)?.map(Self::Image),
            "cab" => crate::cab::Cabinet::open(src)?.map(Self::Cabinet),
            "iso" | "img" | "dmg" => crate::image::Image::open(src)?.map(Self::Image),
            _ => None,
        })
    }
    fn rows(self) -> Vec<Row> {
        match self {
            Self::Rar(a) => a.rows,
            Self::Cabinet(a) => a.rows(),
            Self::Image(a) => a.rows(),
        }
    }
}

/// Возвращает только встроенный каталог. Quick Look не должен запускать процессы.
pub(crate) fn native_catalog(src: &Path, password: Option<&[u8]>) -> Result<Option<Vec<Row>>> {
    Ok(Native::open(src, password)?.map(Native::rows))
}
pub(crate) fn catalog(src: &Path, password: Option<&[u8]>) -> Result<Vec<Row>> {
    if let Some(rows) = native_catalog(src, password)? {
        return Ok(rows);
    }
    let mut text = String::new();
    decode(src, None, password, |input| {
        let n = input
            .take(128 * 1024 * 1024 + 1)
            .read_to_string(&mut text)?;
        ensure!(n <= 128 * 1024 * 1024, "catalog too large");
        Ok(())
    })?;
    let mut rows = vec![];
    let mut seen = HashSet::new();
    let listing = text.replace("\r\n", "\n");
    let listing = listing.trim_start_matches('\n');
    #[cfg(unix)]
    let listing = listing.strip_prefix("Enter password:\n").unwrap_or(listing);
    let listing = listing
        .strip_prefix("Enter password (will not be echoed):\n")
        .unwrap_or(listing);
    for entry in listing.split("\n\n").filter(|s| !s.trim().is_empty()) {
        let mut name = None;
        let mut size = None;
        let mut directory = false;
        let mut encrypted = false;
        let mut day = 0;
        for line in entry.lines() {
            let (k, v) = line.split_once(" = ").context("invalid listing")?;
            match k {
                "Path" => {
                    ensure!(name.is_none());
                    name = Some(v.replace('\\', "/"))
                }
                "Size" => {
                    ensure!(size.is_none());
                    // 7-Zip оставляет пустой размер каталогов ISO и HFS+.
                    if !v.is_empty() {
                        size = Some(v.parse::<u64>()?)
                    }
                }
                "Attributes" => directory |= v.starts_with('D'),
                "Folder" => directory |= v == "+",
                "Encrypted" => encrypted = v == "+",
                "Modified" => {
                    day = v
                        .get(..10)
                        .unwrap_or("")
                        .replace('-', "")
                        .parse()
                        .unwrap_or(0)
                }
                "Symbolic Link" | "Hard Link" if !v.is_empty() => bail!("unsupported link"),
                _ => {}
            }
        }
        let name = name.context("missing name")?;
        for part in name.split('/') {
            crate::validate(part)?
        }
        ensure!(seen.insert(name.clone()), "duplicate member");
        rows.push(Row {
            name,
            directory,
            encrypted,
            day,
            size: if directory {
                0
            } else {
                size.context("unknown size")?
            },
        })
    }
    Ok(rows)
}
fn payload(
    src: &Path,
    key: &str,
    password: Option<&[u8]>,
    read: impl FnOnce(&mut dyn Read) -> Result<()>,
) -> Result<()> {
    decode(src, Some(key), password, read)
}
pub(crate) fn read(
    src: &Path,
    key: &str,
    password: Option<&[u8]>,
    out: &mut dyn Write,
) -> Result<()> {
    if let Some(archive) = Native::open(src, password)? {
        let mut sink = Sink::new(None, false);
        return match archive {
            Native::Rar(a) => a.read(key, out),
            Native::Cabinet(a) => a.visit(&mut sink, Some((key, out))),
            Native::Image(a) => a.visit(&mut sink, Some((key, out))),
        };
    }
    let entry = catalog(src, password)?
        .into_iter()
        .find(|r| r.name == key && !r.directory)
        .context("missing member")?;
    ensure!(entry.size <= 1 << 44);
    payload(src, key, password, |r| {
        ensure!(io::copy(&mut r.take(entry.size + 1), out)? == entry.size);
        Ok(())
    })
}
pub(crate) fn extract(
    src: &Path,
    root: Option<&Path>,
    list: bool,
    password: Option<&[u8]>,
) -> Result<()> {
    let mut sink = Sink::new(root, list);
    // RAR восстанавливает жёсткие ссылки внутри собственного обработчика.
    #[cfg(unix)]
    if src
        .extension()
        .is_some_and(|e| e.eq_ignore_ascii_case("rar"))
    {
        sink.synchronous();
    }
    visit(src, list && root.is_none(), password, &mut sink)?;
    sink.finish()
}
pub(crate) fn visit(
    src: &Path,
    listing: bool,
    password: Option<&[u8]>,
    sink: &mut Sink,
) -> Result<()> {
    if let Some(archive) = Native::open(src, password)? {
        if listing {
            for row in archive.rows() {
                println!("{}\t{}", row.size, row.name)
            }
            return Ok(());
        }
        return match archive {
            Native::Rar(a) => a.visit(false, sink),
            Native::Cabinet(a) => a.visit(sink, None),
            Native::Image(a) => a.visit(sink, None),
        };
    }
    for row in catalog(src, password)? {
        if listing {
            println!("{}\t{}", row.size, row.name);
            continue;
        }
        if row.directory {
            sink.entry(&row.name, true, 0, Default::default(), &mut io::empty())?
        } else {
            payload(src, &row.name, password, |reader| {
                sink.entry(&row.name, false, row.size, Default::default(), reader)
            })?
        }
    }
    Ok(())
}
