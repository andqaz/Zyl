//! Каталоги ZYL для интерфейсов. ZYC1 и ZYC2 передают размеры и даты без разбора JSON.
use crate::containers::{Format, format};
use anyhow::{Context, Result, ensure};
use byteorder::{LittleEndian as Le, WriteBytesExt};
use serde::Serialize;
use std::fs::File;
use std::{
    io::{self, Write},
    path::Path,
};
#[derive(Serialize)]
#[serde(rename_all = "PascalCase")]
pub(crate) struct Row {
    pub(crate) name: String,
    pub(crate) size: u64,
    pub(crate) directory: bool,
    pub(crate) encrypted: bool,
    #[serde(skip)]
    pub(crate) day: u32,
}
pub(crate) fn container(src: &Path) -> Result<Format> {
    if src.extension().is_some_and(|e| e == "001") {
        let kind = format(&src.with_extension(""))?;
        ensure!(matches!(kind, Format::Zyl | Format::Zip | Format::Seven));
        return Ok(kind);
    }
    format(src)
}
pub(crate) fn open(src: &Path) -> Result<Box<dyn crate::seal::Source + Send>> {
    if src.extension().is_some_and(|e| e == "001") {
        return Ok(Box::new(crate::volumes::Series::open(src)?));
    }
    Ok(Box::new(File::open(src)?))
}
/// Передаёт каталог только после верификации архива, без промежуточной распаковки.
pub fn catalog(src: &Path, password: Option<&[u8]>, dated: Option<bool>) -> Result<()> {
    let (rows, label) = entries(src, password)?;
    emit(rows, &label, dated)
}
/// Передаёт Windows список защищённых файлов. Строки не содержат переводов строк.
pub fn encrypted_members(src: &Path, password: Option<&[u8]>) -> Result<()> {
    for row in entries(src, password)?.0 {
        if row.encrypted && !row.directory {
            ensure!(!row.name.contains(['\r', '\n']));
            println!("{}", row.name);
        }
    }
    Ok(())
}
pub(crate) fn entries(src: &Path, password: Option<&[u8]>) -> Result<(Vec<Row>, String)> {
    let mut rows = vec![];
    if crate::external::handles(src) {
        return Ok((crate::external::catalog(src, password)?, String::new()));
    }
    if crate::containers::standalone(src) {
        ensure!(password.is_none());
        let name = src
            .file_stem()
            .and_then(|v| v.to_str())
            .context("missing name")?;
        crate::validate(name)?;
        let mut stream =
            crate::containers::decoder(crate::containers::single_format(src)?, File::open(src)?)?;
        let size = io::copy(&mut stream, &mut io::sink())?;
        rows.push(Row {
            name: name.to_owned(),
            size,
            directory: false,
            encrypted: false,
            day: 0,
        });
        return Ok((rows, String::new()));
    }
    let kind = container(src)?;
    let zip_label;
    let mut label = "";
    match kind {
        Format::Zyl => {
            crate::unpack::visit(
                crate::catalog::open(src, password)?,
                None,
                |path, size, directory, modified, _| {
                    let time = time::OffsetDateTime::from(modified);
                    let day = time.year().max(0) as u32 * 10000
                        + time.month() as u32 * 100
                        + time.day() as u32;
                    rows.push(Row {
                        name: path.to_owned(),
                        size,
                        directory,
                        encrypted: password.is_some(),
                        day,
                    });
                    Ok(false)
                },
            )?;
        }
        Format::Zip => {
            let mut a = zip::ZipArchive::new(open(src)?)?;
            let names = crate::zip_names::Names::detect(&mut a)?;
            zip_label = names.label();
            label = &zip_label;
            for i in 0..a.len() {
                let e = a.by_index_raw(i)?;
                let day = e.last_modified().map_or(0, |t| {
                    t.year() as u32 * 10000 + t.month() as u32 * 100 + t.day() as u32
                });
                rows.push(Row {
                    name: names.name(e.name_raw(), e.name())?,
                    size: e.size(),
                    directory: e.is_dir(),
                    encrypted: e.encrypted(),
                    day,
                })
            }
        }
        Format::Seven => {
            let a = seven::ArchiveReader::new(
                open(src)?,
                seven::Password::new(std::str::from_utf8(password.unwrap_or_default())?),
            )?;
            for entry in &a.archive().files {
                let day = if entry.has_last_modified_date {
                    date((u64::from(entry.last_modified_date) / 10000000) as i64 - 11644473600)
                } else {
                    0
                };
                rows.push(Row {
                    name: entry.name().to_owned(),
                    size: entry.size(),
                    directory: entry.is_directory(),
                    encrypted: password.is_some(),
                    day,
                });
            }
        }
        _ => {
            crate::tar_reader::visit(
                crate::containers::decoder(kind, File::open(src)?)?,
                |name, directory, size, meta, _| {
                    rows.push(Row {
                        name: name.to_owned(),
                        directory,
                        size,
                        encrypted: false,
                        day: meta
                            .modified
                            .and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok())
                            .map_or(0, |t| date(t.as_secs() as i64)),
                    });
                    Ok(false)
                },
            )?;
        }
    }
    Ok((rows, label.to_owned()))
}
/// Передаёт AppKit и GTK даты для сортировки и фильтрации. Формат JSON
/// обычной команды catalog и двоичный протокол WinUI остаются прежними.
#[cfg(unix)]
pub fn desktop_catalog(src: &Path, password: Option<&[u8]>) -> Result<()> {
    use serde::ser::{SerializeSeq, Serializer};
    #[derive(Serialize)]
    #[serde(rename_all = "PascalCase")]
    struct Dated<'a> {
        #[serde(flatten)]
        row: &'a Row,
        #[serde(skip_serializing_if = "Option::is_none")]
        modified_day: Option<u32>,
        #[serde(skip_serializing_if = "Option::is_none")]
        auto_encoding: Option<&'a str>,
    }
    let (rows, label) = entries(src, password)?;
    let mut w = io::BufWriter::new(io::stdout().lock());
    let mut json = serde_json::Serializer::new(&mut w);
    let mut sequence = json.serialize_seq(Some(rows.len()))?;
    for (i, row) in rows.iter().enumerate() {
        sequence.serialize_element(&Dated {
            row,
            modified_day: (row.day != 0).then_some(row.day),
            auto_encoding: (i == 0 && !label.is_empty()).then_some(label.as_str()),
        })?;
    }
    sequence.end()?;
    w.write_all(b"\n")?;
    w.flush()?;
    Ok(())
}

fn emit(rows: Vec<Row>, label: &str, dated: Option<bool>) -> Result<()> {
    let mut w = io::BufWriter::new(io::stdout().lock());
    if let Some(dates) = dated {
        w.write_all(if dates { b"ZYC2" } else { b"ZYC1" })?;
        w.write_u32::<Le>(rows.len().try_into()?)?;
        w.write_u32::<Le>(label.len() as u32)?;
        w.write_all(label.as_bytes())?;
        for r in rows {
            w.write_u64::<Le>(r.size)?;
            w.write_u32::<Le>(0)?;
            if dates {
                w.write_u32::<Le>(r.day)?
            }
            w.write_u32::<Le>(r.name.len().try_into()?)?;
            w.write_u8(r.directory as u8 | ((r.encrypted as u8) << 1))?;
            w.write_all(r.name.as_bytes())?;
        }
    } else {
        if let Some((first, rest)) = rows.split_first().filter(|_| !label.is_empty()) {
            let mut entry = serde_json::to_value(first)?;
            entry["AutoEncoding"] = serde_json::json!(label);
            w.write_all(b"[")?;
            serde_json::to_writer(&mut w, &entry)?;
            for item in rest {
                w.write_all(b",")?;
                serde_json::to_writer(&mut w, item)?
            }
            w.write_all(b"]")?;
        } else {
            serde_json::to_writer(&mut w, &rows)?;
        }
        w.write_all(b"\n")?
    }
    w.flush()?;
    Ok(())
}

/// Преобразует секунды UTC в число YYYYMMDD для каталога.
pub(crate) fn date(seconds: i64) -> u32 {
    time::OffsetDateTime::from_unix_timestamp(seconds).map_or(0, |t| {
        t.year().max(0) as u32 * 10000 + t.month() as u32 * 100 + t.day() as u32
    })
}
/// Передаёт содержимое одной записи без создания дерева файлов.
pub fn read(src: &Path, key: &str, password: Option<&[u8]>, out: &mut dyn Write) -> Result<()> {
    if crate::external::handles(src) {
        return crate::external::read(src, key, password, out);
    }
    if crate::containers::standalone(src) {
        ensure!(
            password.is_none() && src.file_stem().is_some_and(|s| s == key),
            "member not found"
        );
        let mut stream =
            crate::containers::decoder(crate::containers::single_format(src)?, File::open(src)?)?;
        io::copy(&mut stream, out)?;
        return Ok(());
    }
    let file = open(src)?;
    match container(src)? {
        Format::Zyl => return crate::random::cat_with_password(src, key, None, out, password),
        Format::Zip => {
            let mut archive = zip::ZipArchive::new(file)?;
            let names = crate::zip_names::Names::detect(&mut archive)?;
            let mut found = None;
            for i in 0..archive.len() {
                let e = archive.by_index_raw(i)?;
                if names.name(e.name_raw(), e.name())? == key {
                    ensure!(found.is_none(), "ambiguous member");
                    found = Some(i);
                }
            }
            let i = found.context("member not found")?;
            let mut e = if let Some(p) = password {
                archive.by_index_decrypt(i, p)?
            } else {
                archive.by_index(i)?
            };
            ensure!(e.is_file() && !e.is_symlink() && e.size() <= 1 << 44);
            ensure!(io::copy(&mut e, out)? == e.size())
        }
        Format::Seven => {
            let mut a = seven::ArchiveReader::new(
                file,
                seven::Password::new(std::str::from_utf8(password.unwrap_or_default())?),
            )?;
            let mut found = false;
            a.for_each_entries(|e, r| {
                if e.name() != key || e.is_directory() {
                    io::copy(r, &mut io::sink())?;
                    return Ok(true);
                }
                if io::copy(r, out)? != e.size() {
                    return Err(io::Error::other("invalid size"));
                }
                found = true;
                Ok(false)
            })?;
            ensure!(found, "missing entry")
        }
        kind => {
            let found = crate::tar_reader::visit(
                crate::containers::decoder(kind, file)?,
                |name, dir, size, _, input| {
                    if dir || name != key {
                        return Ok(false);
                    }
                    ensure!(io::copy(input, out)? == size);
                    Ok(true)
                },
            )?;
            ensure!(found, "missing entry");
        }
    }
    Ok(())
}
