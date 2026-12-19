//! Обмен с ZIP через потоковый Deflate. Распаковка запрещает ссылки и выход из каталога.
use crate::member_meta::MemberMeta;
use anyhow::{Result, ensure};
use std::{
    fs::File,
    io::{self, Read},
    path::Path,
};
use zip::{CompressionMethod, ZipArchive, ZipWriter, write::SimpleFileOptions};
pub(crate) fn pack(src: &Path, out: &mut File, level: i32, password: Option<&[u8]>) -> Result<()> {
    let mut z = ZipWriter::new(out);
    let opts = if level == 0 {
        SimpleFileOptions::default().compression_method(CompressionMethod::Stored)
    } else {
        SimpleFileOptions::default()
            .compression_method(CompressionMethod::Deflated)
            .compression_level(Some(level as i64))
    };
    let secure = if let Some(p) = password {
        opts.with_aes_encryption(zip::AesMode::Aes256, std::str::from_utf8(p)?)
    } else {
        opts
    };
    crate::pack::walk_container(src, &mut |path, name, m, up| {
        if up {
            return Ok(());
        }
        let meta = MemberMeta::local(m);
        if m.is_symlink() {
            z.add_symlink(
                name,
                crate::classic_links::target(path, name)?,
                meta.zip_options(secure),
            )?;
            return Ok(());
        }
        if m.is_dir() {
            z.add_directory(name, meta.zip_options(opts))?
        } else {
            z.start_file(
                name,
                meta.zip_options(secure)
                    .large_file(m.len() >= u32::MAX as u64),
            )?;
            let mut src = File::open(path)?;
            ensure!(
                io::copy(&mut src, &mut z)? == m.len()
                    && m.modified()? == src.metadata()?.modified()?
            )
        }
        Ok(())
    })?;
    z.finish()?;
    Ok(())
}
pub(crate) fn extract(
    file: impl Read + io::Seek,
    root: Option<&Path>,
    list: bool,
    password: Option<&[u8]>,
) -> Result<()> {
    let mut sink = crate::containers::Sink::new(root, list);
    visit(file, password, &mut sink)?;
    sink.finish()
}
pub(crate) fn visit(
    file: impl Read + io::Seek,
    password: Option<&[u8]>,
    sink: &mut crate::containers::Sink,
) -> Result<()> {
    let mut archive = ZipArchive::new(file)?;
    let names = crate::zip_names::Names::detect(&mut archive)?;

    for i in 0..archive.len() {
        let mut e = if let Some(p) = password {
            archive.by_index_decrypt(i, p)?
        } else {
            archive.by_index(i)?
        };
        let name = names.name(e.name_raw(), e.name())?;
        let mut meta = MemberMeta::zip(e.last_modified(), e.unix_mode());
        meta.modified = e
            .modified_utc()
            .and_then(MemberMeta::filetime)
            .or(meta.modified);
        if e.is_symlink() {
            sink.link(&name, e.size(), meta, &mut e)?;
            continue;
        }
        sink.entry(&name, e.is_dir(), e.size(), meta, &mut e)?
    }
    Ok(())
}
