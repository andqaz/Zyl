//! Обмен с ZIP через потоковый Deflate. Распаковка запрещает ссылки и выход из каталога.
use crate::member_meta::MemberMeta;
use anyhow::{Result, ensure};
use std::{
    fs::File,
    io::{self, Read},
    path::Path,
};
use zip::{CompressionMethod, ZipArchive, ZipWriter, write::SimpleFileOptions};
#[path = "zip_decode.rs"]
mod parallel;

pub(crate) fn pack(src: &Path, out: &mut File, level: i32, password: Option<&[u8]>) -> Result<()> {
    let mut links = crate::classic_links::PackLinks::default();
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
    rayon::in_place_scope_fifo(|scope| -> Result<()> {
        let mut batch = crate::zip_batch::Batch::new(scope);
        crate::pack::walk_container_cached(
            src,
            crate::zip_batch::MAX_FILE,
            &mut |path, name, m, up| {
                if up {
                    return Ok(());
                }
                if password.is_none() && batch.accept(path, name, m) {
                    if batch.full() {
                        batch.submit(&mut z, opts)?;
                    }
                    return Ok(());
                }
                batch.flush(&mut z, opts)?;
                let meta = MemberMeta::local(m);
                if m.is_symlink() {
                    if let Some(dest) = links.resolve(path, name)? {
                        z.add_symlink(name, dest, meta.zip_options(secure))?;
                    }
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
            },
        )?;
        batch.flush(&mut z, opts)
    })?;
    z.finish()?;
    links.report();
    Ok(())
}
pub(crate) fn extract(
    file: impl Read + io::Seek,
    root: Option<&Path>,
    list: bool,
    password: Option<&[u8]>,
) -> Result<()> {
    let mut sink = crate::containers::Sink::new(root, list);
    #[cfg(windows)]
    sink.zip_pipeline();
    visit(file, password, &mut sink)?;
    sink.finish()
}
pub(crate) fn visit(
    file: impl Read + io::Seek,
    password: Option<&[u8]>,
    sink: &mut crate::containers::Sink,
) -> Result<()> {
    visit_archive(ZipArchive::new(file)?, password, sink)
}

/// Для одного короткого файла используем откат NTFS без запуска помощника.
/// В остальных случаях передаём уже прочитанный каталог обычному распаковщику.
#[cfg(windows)]
pub(super) fn extract_local(source: &Path, dir: &Path, smart: bool, wrap: bool) -> Result<()> {
    let mut archive = ZipArchive::new(File::open(source)?)?;
    if archive.len() == 1 && !dir.try_exists()? {
        let names = crate::zip_names::Names::detect(&mut archive)?;
        let mut entry = archive.by_index(0)?;
        let name = names.name(entry.name_raw(), entry.name())?;
        if entry.is_file()
            && !entry.encrypted()
            && entry.size() <= 128 << 10
            && !name.contains(['/', '\\'])
            && crate::seven_ntfs::publish_one(dir, &name, |sink| {
                sink.entry(&name, false, entry.size(), metadata(&entry), &mut entry)
            })?
        {
            if smart {
                println!("OUTPUT {}", dir.display());
            }
            return Ok(());
        }
    }
    let workspace = crate::workspace::Workspace::start(crate::parent(dir)?)?;
    let stage = tempfile::tempdir_in(workspace.path())?;
    let mut sink = crate::containers::Sink::new(Some(stage.path()), false);
    sink.zip_pipeline();
    visit_archive(archive, None, &mut sink)?;
    sink.finish()?;
    let actual = crate::publish::directory(stage.path(), dir, smart, wrap)?;
    if smart {
        println!("OUTPUT {}", actual.display());
    }
    Ok(())
}

fn visit_archive(
    archive: ZipArchive<impl Read + io::Seek>,
    password: Option<&[u8]>,
    sink: &mut crate::containers::Sink,
) -> Result<()> {
    if password.is_none() && sink.independent_zip() && rayon::current_thread_index().is_none() {
        // Смешанные наборы оставляют отдельную очередь для мелких файлов.
        let small_tree = archive.len() >= 1024
            && (0..archive.len()).all(|i| {
                archive
                    .deflate_info(i)
                    .is_none_or(|(size, _, _)| size <= 128 << 10)
            });
        let workers = crate::zip_schedule::workers();
        // На двух ядрах Linux передача мелких файлов через очередь дороже
        // прямой записи. Для смешанных архивов оставляем параллельный путь.
        #[cfg(target_os = "linux")]
        if small_tree && workers <= 2 {
            return visit_impl(archive, password, sink, None);
        }
        // На длинной очереди часть работников ждёт NTFS. Пока дескриптор
        // занят, другой работник может декодировать следующий файл.
        let overlap = cfg!(windows) && archive.len() >= 1024 && workers < 4;
        let batch =
            parallel::Batch::new(small_tree, if overlap { 4 } else { workers }, archive.len());
        // Для однопоточного вывода коротких записей достаточно фонового писателя.
        if (0..archive.len()).any(|i| {
            archive
                .parallel_info(i)
                .is_some_and(|(size, packed, _)| batch.eligible(size, packed))
        }) {
            if overlap {
                let pool = rayon::ThreadPoolBuilder::new().num_threads(4).build()?;
                return pool.in_place_scope_fifo(|scope| {
                    visit_impl(archive, password, sink, Some((scope, batch)))
                });
            }
            return rayon::in_place_scope_fifo(|scope| {
                visit_impl(archive, password, sink, Some((scope, batch)))
            });
        }
    }
    visit_impl(archive, password, sink, None)
}
fn visit_impl(
    mut archive: ZipArchive<impl Read + io::Seek>,
    password: Option<&[u8]>,
    sink: &mut crate::containers::Sink<'_>,
    mut worker: Option<(&rayon::ScopeFifo<'_>, parallel::Batch)>,
) -> Result<()> {
    let names = crate::zip_names::Names::detect(&mut archive)?;

    for i in 0..archive.len() {
        if let Some((scope, batch)) = &mut worker
            && let Some((size, packed, crc)) = archive.parallel_info(i)
            && batch.eligible(size, packed)
        {
            let mut e = archive.by_index_raw(i)?;
            let name = names.name(e.name_raw(), e.name())?;
            batch.push(scope, sink, name, metadata(&e), crc, &mut e)?;
            continue;
        }
        let mut e = if let Some(p) = password {
            archive.by_index_decrypt(i, p)?
        } else {
            archive.by_index(i)?
        };
        let name = names.name(e.name_raw(), e.name())?;
        let meta = metadata(&e);
        if e.is_symlink() {
            sink.link(&name, e.size(), meta, &mut e)?;
            continue;
        }
        sink.entry(&name, e.is_dir(), e.size(), meta, &mut e)?
    }
    if let Some((scope, mut batch)) = worker {
        batch.flush(scope)?;
    }
    Ok(())
}

fn metadata(e: &zip::ZipFile<'_>) -> MemberMeta {
    let mut meta = MemberMeta::zip(e.last_modified(), e.unix_mode());
    meta.modified = e
        .modified_utc()
        .and_then(MemberMeta::filetime)
        .or(meta.modified);
    meta
}
