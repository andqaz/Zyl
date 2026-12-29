//! Общие операции ядра Zyl для командной строки и интеграционных тестов.
pub mod cab;
mod classic_links;
mod classic_output;
pub use zyl_codecs as codecs;
mod commit;
mod containers;
pub mod control;
mod seven_input;
#[cfg(windows)]
mod seven_ntfs;
#[cfg(any(windows, target_os = "macos"))]
mod seven_output;
#[cfg(windows)]
mod seven_small;

pub mod jobs;
mod member_meta;
mod tar_reader;
mod tar_writer;
#[cfg(unix)]
pub mod update;
pub use containers::{check_stream, single};
pub mod checksums;
mod dedup;
pub mod viewer;
pub mod workspace;
use containers::{Format, format};
pub mod archive_map;
mod binary;
mod blocks;
pub mod catalog;
#[cfg(target_os = "macos")]
mod darwin_acl;
mod dense;
pub mod edit;
mod external;
mod frames;
mod image;
mod index;
mod links;
mod portable_links;
#[cfg(windows)]
pub use links::set_link_retry;
mod metadata;
#[cfg(windows)]
mod ntfs;
mod rar;
#[cfg(unix)]
mod xattrs;
pub use unpack::{extract_metadata, read_stream};
mod add_members;
mod output;
mod pack;
pub mod preview;
pub mod progress;
mod publish;
pub mod random;
pub mod recovery;
mod repack;
pub mod replace_member;
pub use add_members::add_members;
mod replay;
pub mod sdk;
mod seal;
pub mod session;
pub mod sfx;
mod sparse;
pub mod transcode;
mod unpack;
pub mod volumes;
mod zip_batch;
mod zip_io;
#[cfg(windows)]
mod zip_iocp;
pub mod zip_names;
pub mod zip_plan;
pub mod zip_repair;
mod zip_schedule;
pub mod zip_update;
use anyhow::{Context, Result, ensure};
use std::{fs, path::Path};
const MAGIC: &[u8; 8] = b"ZYL\x1a\x00\x0c\r\n";
fn validate(name: &str) -> Result<()> {
    let base = name
        .split('.')
        .next()
        .unwrap_or_default()
        .trim_end()
        .to_ascii_uppercase();
    ensure!(
        !name.is_empty()
            && name.len() <= 1020
            && !name.ends_with(['.', ' '])
            && !name
                .chars()
                .any(|c| c.is_control() || "/\\:*?\"<>|".contains(c))
            && !matches!(
                base.as_str(),
                "CON" | "AUX" | "PRN" | "NUL" | "CONIN$" | "CONOUT$"
            )
            && !((base.starts_with("COM") || base.starts_with("LPT"))
                && matches!(
                    base.get(3..),
                    Some("1" | "2" | "3" | "4" | "5" | "6" | "7" | "8" | "9" | "¹" | "²" | "³")
                )),
        "unsafe file name {name:?}"
    );
    Ok(())
}

fn check_password(kind: Format, password: Option<&[u8]>) -> Result<()> {
    if let Some(p) = password {
        ensure!(
            matches!(kind, Format::Zyl | Format::Zip | Format::Seven)
                && (1..=4096).contains(&p.len()),
            "invalid password or unsupported format"
        )
    }
    Ok(())
}
fn parent(p: &Path) -> Result<&Path> {
    let p = p.parent().context("missing parent")?;
    Ok(if p.as_os_str().is_empty() {
        Path::new(".")
    } else {
        p
    })
}
/// Создаёт ZIP или ZYL в новом файле. При ошибке временный файл удаляется.
pub fn pack(source: &Path, dest: &Path, level: i32, password: Option<&[u8]>) -> Result<()> {
    pack_options(source, dest, level, password, false)
}
/// Выбирает плотное сжатие ZYL по фактической длине кандидатов.
pub fn pack_options(
    source: &Path,
    dest: &Path,
    level: i32,
    password: Option<&[u8]>,
    dense: bool,
) -> Result<()> {
    pack_profile(
        source,
        dest,
        level,
        password,
        dense,
        SevenProfile {
            solid: true,
            ppmd: false,
        },
    )
}
fn pack_profile(
    source: &Path,
    dest: &Path,
    level: i32,
    password: Option<&[u8]>,
    dense: bool,
    seven: SevenProfile,
) -> Result<()> {
    ensure!(
        (0..=9).contains(&level) && !dest.try_exists()?,
        "invalid level or existing destination"
    );
    if image::supported(dest) {
        ensure!(!dense && password.is_none(), "image encryption unavailable");
        return image::create(source, dest);
    }
    if containers::standalone(dest) {
        ensure!(!dense && password.is_none());
        return single(source, dest, level as u32, true);
    }
    if dest
        .extension()
        .is_some_and(|s| s.eq_ignore_ascii_case("cab"))
    {
        ensure!(password.is_none() && !dense);
        return cab::create(source, dest, level as u32, false, false);
    }
    let base = parent(dest)?.canonicalize()?;
    ensure!(
        !base.starts_with(source.canonicalize()?),
        "output inside input"
    );
    let kind = format(dest)?;
    ensure!(!dense || kind == Format::Zyl);
    check_password(kind, password)?;
    #[cfg(any(windows, target_os = "macos"))]
    if kind == Format::Seven {
        return seven_output::pack(&base, source, dest, level as u32, password, seven);
    }
    if kind == Format::Zip {
        return workspace::pending::publish(&base, dest, |out| {
            zip_io::pack(source, out, level, password)
        });
    }
    let workspace = workspace::Workspace::start(&base)?;
    let mut temp = workspace.temporary("")?;
    if let Some(pw) = password.filter(|_| kind == Format::Zyl) {
        seal::write(temp.as_file_mut(), pw, |w| {
            pack::write(source, w, level, dense)
        })?
    } else if kind != Format::Zyl {
        containers::pack(
            kind,
            source,
            temp.as_file_mut(),
            level as u32,
            password,
            seven,
        )?
    } else {
        pack::write(source, temp.as_file_mut(), level, dense)?
    }
    control::checkpoint()?;
    temp.as_file().sync_all()?;
    temp.persist_noclobber(dest)?;
    Ok(())
}
/// Создаёт 7z с независимыми файлами или общими блоками. Если задана
/// ширина томов в байтах, публикует серию с суффиксом .001.
pub fn pack_seven(
    source: &Path,
    dest: &Path,
    level: i32,
    password: Option<&[u8]>,
    solid: bool,
    width: Option<u64>,
) -> Result<()> {
    pack_seven_profile(
        source,
        dest,
        level,
        password,
        SevenProfile { solid, ppmd: false },
        width,
    )
}
/// Выбор группировки и алгоритма для блоков данных 7z.
#[derive(Clone, Copy)]
pub struct SevenProfile {
    /// Объединять соседние файлы в один поток.
    pub solid: bool,
    /// Применять PPMd7 вместо LZMA2 для текстовых данных.
    pub ppmd: bool,
}
/// Создаёт обычный или многотомный 7z. PPMd имеет фиксированные параметры.
pub fn pack_seven_profile(
    source: &Path,
    dest: &Path,
    level: i32,
    password: Option<&[u8]>,
    profile: SevenProfile,
    width: Option<u64>,
) -> Result<()> {
    ensure!(format(dest)? == Format::Seven && (!profile.ppmd || level > 0));
    if let Some(width) = width {
        volumes::pack_profile(source, dest, level, width, password, false, profile)
    } else {
        pack_profile(source, dest, level, password, false, profile)
    }
}
/// Проверяет контейнер, перечисляет пути либо распаковывает в новый каталог.
/// Повреждённый архив не публикуется. Существующие файлы не заменяются.
pub fn unpack(
    source: &Path,
    dest: Option<&Path>,
    list: bool,
    password: Option<&[u8]>,
) -> Result<()> {
    extract_options(source, dest, list, password, false, false)
}
/// Возвращает корневую папку рядом с архивом в режиме быстрой распаковки.
/// При совпадении имён добавляет номер, не затирая существующие данные.
pub fn extract_options(
    source: &Path,
    dest: Option<&Path>,
    list: bool,
    password: Option<&[u8]>,
    smart: bool,
    wrap: bool,
) -> Result<()> {
    let workspace;
    let temp = if let Some(dir) = dest {
        ensure!(smart || !dir.try_exists()?, "destination exists");
        #[cfg(any(windows, target_os = "macos"))]
        if matches!(format(source), Ok(Format::Seven)) {
            check_password(Format::Seven, password)?;
            return seven_output::extract(source, dir, password, list, smart, wrap);
        }
        if !list
            && source
                .extension()
                .is_some_and(|ext| ext.eq_ignore_ascii_case("rar"))
            && rar::small::should_overlap(source.metadata()?.len())
        {
            return rar::small::extract(source, dir, password, smart, wrap);
        }
        #[cfg(windows)]
        if !list && password.is_none() && matches!(format(source), Ok(Format::Zip)) {
            return zip_io::extract_local(source, dir, smart, wrap);
        }
        workspace = workspace::Workspace::start(parent(dir)?)?;
        Some(tempfile::tempdir_in(workspace.path())?)
    } else {
        None
    };
    let root = temp.as_ref().map(|d| d.path());
    if containers::standalone(source) {
        ensure!(password.is_none());
        let stem = source
            .file_stem()
            .and_then(|s| s.to_str())
            .context("missing stem")?;
        validate(stem)?;
        if let Some(root) = root {
            single(source, &root.join(stem), 0, false)?;
        } else if list {
            viewer::catalog(source, None, None)?;
        } else {
            check_stream(source, None)?;
        }
    } else if external::handles(source) {
        external::extract(source, root, list, password)?
    } else if source.extension().is_some_and(|s| s == "001") {
        let parts = volumes::Series::open(source)?;
        let kind = format(&source.with_extension(""))?;
        if kind == Format::Zip {
            zip_io::extract(parts, root, list, password)?
        } else if kind == Format::Seven {
            containers::extract(kind, parts, root, list, password)?
        } else {
            let input: Box<dyn std::io::Read> = if let Some(p) = password {
                seal::open(parts, p)?
            } else {
                Box::new(parts)
            };
            unpack::read(input, root, list)?
        }
    } else {
        let f = fs::File::open(source)?;
        let kind = format(source)?;
        check_password(kind, password)?;
        if let Some(pw) = password.filter(|_| kind == Format::Zyl) {
            unpack::read(seal::open(f, pw)?, root, list)?
        } else if kind == Format::Zip {
            zip_io::extract(f, root, list, password)?
        } else if kind != Format::Zyl {
            containers::extract(kind, f, root, list, password)?
        } else {
            unpack::read(Box::new(f), root, list)?
        }
    }
    if let (Some(tmp), Some(dir)) = (temp, dest) {
        let actual = publish::directory(tmp.path(), dir, smart, wrap)?;
        if smart {
            println!("OUTPUT {}", actual.display())
        }
    }
    Ok(())
}

/// Считает объём обычных файлов для прогресса CLI, не переходя по ссылкам.
pub fn source_size(root: &Path) -> Result<u64> {
    let mut size = 0u64;
    pack::walk_snapshot(root, &mut |_, _, m, _| {
        if m.is_file() {
            size = size.saturating_add(m.len())
        }
        Ok(())
    })?;
    Ok(size)
}
