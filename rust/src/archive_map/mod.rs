//! Карта архива для WinUI. Вычисляет размеры групп и пробует реальные
//! кодеки Zyl, не изменяя исходный контейнер.
mod duplicates;
use anyhow::{Context, Result, ensure};
use serde::Serialize;
use std::{collections::BTreeMap, fs::File, path::Path};
const CATEGORIES: [&str; 7] = [
    "jpg jpeg png gif webp tif tiff svg raw heic psd avif bmp ico dng",
    "mp4 mov avi mkv webm m4v mp3 flac wav m4a aac ogg wma",
    "doc docx pdf txt md html htm rtf odt ppt pptx epub",
    "csv xml json xlsx xls sql sqlite db parquet tsv log yaml yml",
    "go rs js jsx ts tsx py sh css scss c cpp h cs java swift php vue rb kt toml",
    "zip 7z rar zyl gz xz tar bz2 lz4 zst iso dmg wim cab",
    "exe dll msi msix so bin apk appx deb rpm sys",
];
const LIMIT: u64 = (1 << 53) - 1;

#[derive(Serialize)]
#[serde(rename_all = "PascalCase")]
struct Entry {
    name: String,
    size: u64,
    packed: u64,
    directory: bool,
    encrypted: bool,
    #[serde(skip)]
    index: usize,
    #[serde(skip)]
    special: bool,
}
#[derive(Default, Serialize)]
#[serde(rename_all = "PascalCase")]
struct Group {
    #[serde(rename = "ID")]
    id: usize,
    label: String,
    path: String,
    direct: bool,
    count: u64,
    size: u64,
    packed: u64,
    top: Vec<Entry>,
}
impl Group {
    fn include(&mut self, e: Entry) {
        if e.directory {
            return;
        }
        self.count += 1;
        self.size += e.size;
        self.packed += e.packed;
        let at = self.top.partition_point(|v| v.size >= e.size);
        if at < 5 {
            self.top.insert(at, e);
            self.top.truncate(5);
        }
    }
}
fn category(name: &str) -> usize {
    let ext = Path::new(name)
        .extension()
        .and_then(|v| v.to_str())
        .unwrap_or("")
        .to_ascii_lowercase();
    CATEGORIES
        .iter()
        .position(|group| group.split_whitespace().any(|s| s == ext))
        .unwrap_or(7)
}
fn entries(path: &Path, exact: bool) -> Result<Vec<Entry>> {
    if !exact {
        return Ok(crate::viewer::entries(path, None)?
            .0
            .into_iter()
            .enumerate()
            .map(|(index, e)| Entry {
                index,
                name: e.name,
                size: e.size,
                packed: 0,
                directory: e.directory,
                encrypted: e.encrypted,
                special: false,
            })
            .collect());
    }
    let mut a = zip::ZipArchive::new(File::open(path)?)?;
    let names = crate::zip_names::Names::detect(&mut a)?;
    let mut all = Vec::new();
    let mut ranges = vec![];
    let length = path.metadata()?.len();
    for index in 0..a.len() {
        let e = a.by_index_raw(index)?;
        let start = e.data_start();
        let packed = e.compressed_size();
        ensure!(start <= length && packed <= length - start);
        if packed != 0 {
            ranges.push((start, start + packed))
        }
        all.push(Entry {
            index,
            name: names.name(e.name_raw(), e.name())?,
            directory: e.is_dir(),
            special: e.is_symlink(),
            size: e.size(),
            packed,
            encrypted: e.encrypted(),
        });
    }
    ranges.sort_unstable();
    ensure!(
        ranges.windows(2).all(|pair| pair[0].1 <= pair[1].0),
        "overlapping ZIP records"
    );
    Ok(all)
}
fn trials(path: &Path) -> Result<Vec<serde_json::Value>> {
    let ws = crate::workspace::Workspace::start(&std::env::temp_dir())?;
    let stage = tempfile::tempdir_in(ws.path())?;
    let source = stage.path().join("input");
    crate::unpack(path, Some(&source), false, None)?;
    let mut results = vec![];
    for (ext, label) in [
        ("zip", "ZIP · 9"),
        ("zyl", "ZYL Solid · 9"),
        ("7z", "7z Solid · 9"),
    ] {
        let target = stage.path().join(format!("trial.{ext}"));
        if ext == "zyl" {
            crate::jobs::snapshot(&source, &target, 9, None, 0, true, None)?;
        } else {
            crate::pack(&source, &target, 9, None)?;
            crate::unpack(&target, None, false, None)?;
        }
        results.push(serde_json::json!({"Label":label,"Bytes":target.metadata()?.len()}));
        std::fs::remove_file(target)?;
    }
    Ok(results)
}
/// Возвращает совместимый с WinUI JSON. Выбор режима влияет на объём чтения.
/// Результат отклоняется при обнаружении изменения архива во время анализа.
pub fn analyze(path: &Path, mode: &str, prefix: &str) -> Result<serde_json::Value> {
    ensure!(matches!(
        mode,
        "inspect" | "compare" | "folders" | "duplicates"
    ));
    let before = path.metadata()?;
    ensure!(before.is_file());
    let exact = path
        .extension()
        .is_some_and(|e| e.eq_ignore_ascii_case("zip"));
    let items = entries(path, exact)?;
    let mut size = 0;
    let mut packed = 0;
    for e in items.iter().filter(|e| !e.directory) {
        ensure!(e.size <= LIMIT - size && e.packed <= LIMIT - packed);
        size += e.size;
        packed += e.packed;
    }
    ensure!(!exact || packed <= before.len());
    let result = if mode == "duplicates" {
        duplicates::find(path, items, exact)?
    } else {
        report(path, items, mode, prefix, exact, before.len())?
    };
    let after = path.metadata()?;
    ensure!(
        before.len() == after.len() && before.modified()? == after.modified()?,
        "archive changed"
    );
    Ok(result)
}
fn report(
    path: &Path,
    items: Vec<Entry>,
    mode: &str,
    prefix: &str,
    exact: bool,
    disk: u64,
) -> Result<serde_json::Value> {
    let encrypted = items.iter().any(|e| e.encrypted);
    let can = exact
        && !encrypted
        && items.len() <= 20000
        && !items.iter().any(|e| e.special)
        && items.iter().any(|e| !e.directory && e.size > 0);
    let mut groups = BTreeMap::new();
    for e in items {
        if mode == "folders" {
            let name = e.name.replace('\\', "/");
            let Some(rel) = name.strip_prefix(prefix).filter(|v| !v.is_empty()) else {
                continue;
            };
            let direct = !e.directory && !rel.contains('/');
            let child = rel.split('/').next().context("invalid path")?;
            let key = if direct {
                prefix.into()
            } else {
                format!("{prefix}{child}/")
            };
            groups
                .entry(key.clone())
                .or_insert_with(|| Group {
                    direct,
                    path: key,
                    label: if direct {
                        "Файлы в этой папке".into()
                    } else {
                        child.into()
                    },
                    ..Group::default()
                })
                .include(e);
        } else if !e.directory {
            let id = category(&e.name);
            groups
                .entry(id.to_string())
                .or_insert_with(|| Group {
                    id,
                    ..Group::default()
                })
                .include(e);
        }
    }
    let mut groups: Vec<_> = groups.into_values().collect();
    if mode == "folders" {
        for (i, g) in groups.iter_mut().enumerate() {
            g.id = i % 8
        }
    }
    let trials = if mode == "compare" {
        ensure!(can, "comparison unavailable");
        trials(path)?
    } else {
        vec![]
    };
    Ok(
        serde_json::json!({"Count":groups.iter().map(|g|g.count).sum::<u64>(),"Size":groups.iter().map(|g|g.size).sum::<u64>(),
        "Packed":groups.iter().map(|g|g.packed).sum::<u64>(),"Disk":disk,"Exact":exact,"CanCompare":can,"Encrypted":encrypted,"Extensions":CATEGORIES,"Groups":groups,"Trials":trials}),
    )
}
