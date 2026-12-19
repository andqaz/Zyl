//! Потоковая конвертация последовательных контейнеров. Применяет общий
//! валидатор путей распаковки и проверяет готовый архив до публикации.
use crate::containers::{self, Format, Sink, format};
use crate::member_meta::MemberMeta;
use anyhow::{Context, Result, ensure};
use seven::{ArchiveEntry, ArchiveWriter};
use std::{
    collections::HashSet,
    fs::File,
    io::{self, Read},
    path::Path,
};
use zip::{CompressionMethod, ZipWriter, write::SimpleFileOptions};

// ZIP и 7z не имеют переносимого представления жёсткой ссылки.
// В этом случае повторяем сборку через закрытый каталог с настоящими файлами.
#[derive(Debug)]
struct NeedsTree;
impl std::fmt::Display for NeedsTree {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.write_str("hard link needs a staging tree")
    }
}
impl std::error::Error for NeedsTree {}

pub(crate) fn visit(
    src: &Path,
    password: Option<&[u8]>,
    mut accept: impl FnMut(&str, bool, u64, MemberMeta, &mut dyn Read) -> Result<()>,
) -> Result<()> {
    visit_all(src, password, |name, dir, size, meta, r| {
        ensure!(
            !meta.is_link() && !meta.is_hardlink(),
            "operation cannot represent symbolic links"
        );
        accept(name, dir, size, meta, r)
    })
}
fn visit_all(
    src: &Path,
    password: Option<&[u8]>,
    mut accept: impl FnMut(&str, bool, u64, MemberMeta, &mut dyn Read) -> Result<()>,
) -> Result<()> {
    let mut files = HashSet::new();
    let mut dirs = HashSet::new();
    let mut names = HashSet::new();
    let mut bytes = 0;
    let mut forward = |name: &str, dir: bool, size: u64, meta: MemberMeta, input: &mut dyn Read| {
        bytes += name.len() + 64;
        ensure!(
            bytes <= crate::index::LIMIT
                && name.len() <= 65535
                && names.insert(name.to_lowercase()),
            "duplicate or oversized path"
        );
        for (i, _) in name.match_indices('/') {
            let parent = name[..i].to_lowercase();
            ensure!(!files.contains(&parent), "parent is a file");
            if !dirs.contains(&parent) {
                bytes += parent.len() + 32;
                ensure!(bytes <= crate::index::LIMIT);
                dirs.insert(parent);
            }
        }
        if !dir {
            let key = name.to_lowercase();
            ensure!(!dirs.contains(&key), "file conflicts with directory");
            files.insert(key);
        }
        accept(name, dir, size, meta, input)
    };
    let mut sink = Sink::forward(&mut forward);
    if crate::external::handles(src) {
        return crate::external::visit(src, false, password, &mut sink);
    }
    let file = crate::viewer::open(src)?;
    match crate::viewer::container(src)? {
        Format::Zip => crate::zip_io::visit(file, password, &mut sink),
        kind => containers::visit(kind, file, password, &mut sink),
    }
}

fn zip(src: &Path, out: &mut File, level: i32, password: Option<&[u8]>) -> Result<()> {
    let mut writer = ZipWriter::new(out);
    let opts = if level == 0 {
        SimpleFileOptions::default().compression_method(CompressionMethod::Stored)
    } else {
        SimpleFileOptions::default()
            .compression_method(CompressionMethod::Deflated)
            .compression_level(Some(level.into()))
    };
    let secure = if let Some(p) = password {
        opts.with_aes_encryption(zip::AesMode::Aes256, std::str::from_utf8(p)?)
    } else {
        opts
    };
    visit_all(src, password, |name, dir, size, meta, r| {
        ensure!(!meta.is_hardlink(), NeedsTree);
        let opts = meta.zip_options(if dir { opts } else { secure });
        if meta.is_link() {
            let mut target = String::new();
            r.read_to_string(&mut target)?;
            writer.add_symlink(name, target, opts)?;
        } else if dir {
            writer.add_directory(name, opts)?
        } else {
            writer.start_file(name, opts.large_file(size >= u32::MAX as u64))?;
            ensure!(io::copy(r, &mut writer)? == size);
        }
        Ok(())
    })?;
    writer.finish()?;
    Ok(())
}
fn seven(src: &Path, out: &mut File, level: i32, password: Option<&[u8]>) -> Result<()> {
    let mut writer = containers::seven_writer(out, level as u32, password)?;
    visit_all(src, password, |name, dir, size, meta, r| {
        push_seven(&mut writer, name, dir, size, meta, r)
    })?;
    writer.finish()?;
    Ok(())
}

/// Добавляет запись, включая пустые файлы и каталоги без флага удаления.
pub(crate) fn push_seven(
    writer: &mut ArchiveWriter<&mut File>,
    name: &str,
    dir: bool,
    size: u64,
    meta: MemberMeta,
    r: &mut dyn Read,
) -> Result<()> {
    ensure!(!meta.is_hardlink(), NeedsTree);
    let mut e = if dir {
        ArchiveEntry::new_directory(name)
    } else {
        ArchiveEntry::new_file(name)
    };
    meta.apply_seven(&mut e);
    if size == 0 {
        e.has_stream = false;

        writer.push_archive_entry::<File>(e, None)?;
    } else {
        ensure!(writer.push_archive_entry(e, Some(r))?.size() == size);
    }
    Ok(())
}

// Размер каждой записи проверяет Sink. Не позволяем ошибочному размеру
// сместить границу следующего заголовка TAR.
fn tar(src: &Path, out: &mut dyn io::Write) -> Result<()> {
    visit_all(src, None, |name, dir, size, meta, input| {
        crate::tar_writer::append(out, name, dir, size, meta, input)
    })?;
    crate::tar_writer::finish(out)?;
    Ok(())
}
pub(crate) fn convert(
    src: &Path,
    dest: &Path,
    level: i32,
    stage: &Path,
    password: Option<&[u8]>,
) -> Result<bool> {
    let Ok(target) = format(dest) else {
        return Ok(false);
    };
    ensure!(
        password.is_none() || matches!(target, Format::Zip | Format::Seven | Format::Zyl),
        "destination does not support encryption"
    );
    let source = crate::viewer::container(src).ok();
    let snapshot = source == Some(Format::Zyl) && target == Format::Zyl;
    if !snapshot
        && (target == Format::Zyl
            || (!crate::external::handles(src) && !source.is_some_and(|k| k != Format::Zyl)))
    {
        return Ok(false);
    }
    ensure!((0..=9).contains(&level));
    let before = src.metadata()?;
    let path = stage.join(dest.file_name().context("missing filename")?);
    let mut out = File::create_new(&path)?;
    if snapshot {
        crate::transcode::snapshot(src, &mut out, level, password)?;
    } else if matches!(target, Format::Zip | Format::Seven) {
        let result = if target == Format::Zip {
            zip(src, &mut out, level, password)
        } else {
            seven(src, &mut out, level, password)
        };
        if result.as_ref().is_err_and(|e| e.is::<NeedsTree>()) {
            drop(out);
            std::fs::remove_file(path)?;
            return Ok(false);
        }
        result?;
    } else {
        containers::encode_stream(target, &mut out, level as u32, |w| tar(src, w))?
    }
    out.sync_all()?;
    drop(out);
    let after = src.metadata()?;
    ensure!(
        after.len() == before.len() && after.modified()? == before.modified()?,
        "input changed"
    );
    crate::unpack(&path, None, false, password)?;
    crate::publish::directory(&path, dest, false, false)?;
    Ok(true)
}
