//! Переносит правку из редактора WinUI в новую копию ZIP или 7z.
//! Поток исходной записи дочитывается для проверки даже при полной замене.
use crate::{
    containers::{self, Format, format},
    member_meta::MemberMeta,
    repack,
};
use anyhow::{Result, ensure};
use std::{
    fs::File,
    io::{self, Read},
    path::Path,
};
use zip::{ZipWriter, write::SimpleFileOptions};

/// Заменяет одну существующую запись. Не перезаписывает назначение.
/// Неверный пароль, отсутствующее имя или изменение источника отменяют публикацию.
pub fn replace(
    src: &Path,
    key: &str,
    local: &Path,
    dest: &Path,
    password: Option<&[u8]>,
) -> Result<()> {
    let kind = format(src)?;
    ensure!(
        matches!(kind, Format::Zip | Format::Seven)
            && format(dest)? == kind
            && !dest.try_exists()?
    );
    ensure!(local.symlink_metadata()?.is_file());
    let mut input = File::open(local)?;
    let snapshot = input.metadata()?;
    let before = crate::checksums::hash(src, "sha256")?;
    let stage = crate::workspace::Workspace::start(crate::parent(dest)?)?;
    let mut output = tempfile::NamedTempFile::new_in(stage.path())?;
    let mut replaced = false;
    let mut write = |emit: &mut containers::Receiver<'_>| {
        repack::visit(src, password, |name, dir, size, meta, r| {
            if name != key {
                return emit(name, dir, size, meta, r);
            }
            ensure!(!dir && !replaced, "ambiguous member");
            ensure!(io::copy(r, &mut io::sink())? == size);
            replaced = true;
            emit(
                name,
                false,
                snapshot.len(),
                MemberMeta::local(&snapshot),
                &mut input,
            )
        })
    };
    if kind == Format::Zip {
        let mut writer = ZipWriter::new(output.as_file_mut());
        let mut options =
            SimpleFileOptions::default().compression_method(zip::CompressionMethod::Deflated);
        if let Some(p) = password {
            options = options.with_aes_encryption(zip::AesMode::Aes256, std::str::from_utf8(p)?)
        }
        write(&mut |name, dir, size, meta, r| {
            let opts = meta.zip_options(options);
            if dir {
                writer.add_directory(name, opts)?
            } else {
                writer.start_file(name, opts.large_file(size >= u32::MAX as u64))?;
                ensure!(io::copy(r, &mut writer)? == size);
            }
            Ok(())
        })?;
        writer.finish()?.sync_all()?;
    } else {
        let mut writer = containers::seven_writer(output.as_file_mut(), 5, password)?;
        write(&mut |name, dir, size, meta, r| {
            repack::push_seven(&mut writer, name, dir, size, meta, r)
        })?;
        writer.finish()?.sync_all()?;
    }
    ensure!(
        replaced
            && input.metadata()?.modified()? == snapshot.modified()?
            && input.read(&mut [0])? == 0,
        "missing or changed member"
    );
    if kind == Format::Zip {
        crate::zip_io::extract(output.reopen()?, None, false, password)?;
    } else {
        containers::extract(kind, output.reopen()?, None, false, password)?;
    }
    ensure!(
        before == crate::checksums::hash(src, "sha256")?,
        "archive changed"
    );
    output.persist_noclobber(dest)?;
    Ok(())
}
