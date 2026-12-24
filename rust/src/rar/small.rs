//! Совмещает открытие небольших RAR с подготовкой защищённого каталога.
//! Проверка CRC, обработка имён и публикация остаются в общем коде ядра.
use super::{Reader, Sink};
use anyhow::{Context, Result};
use std::path::Path;

/// Ограничивает быстрый путь малыми архивами, сохраняя обработку крупных потоков.
pub(crate) fn should_overlap(bytes: u64) -> bool {
    const SMALL_ARCHIVE_LIMIT: u64 = 2 * 1024 * 1024;
    bytes <= SMALL_ARCHIVE_LIMIT
}

fn stage(parent: &Path) -> Result<(tempfile::TempDir, crate::workspace::Workspace)> {
    #[cfg(windows)]
    let guard = crate::workspace::windows::start(parent)?;
    #[cfg(not(windows))]
    let guard = crate::workspace::Workspace::start(parent)?;
    Ok((tempfile::tempdir_in(guard.path())?, guard))
}

/// Декодирует первый обычный файл параллельно с запуском помощника.
/// Ссылки, пустые архивы и каталоги проходят через обычный обработчик.
pub(crate) fn extract(
    source: &Path,
    dest: &Path,
    password: Option<&[u8]>,
    smart: bool,
    wrap: bool,
) -> Result<()> {
    let parent = crate::parent(dest)?;
    #[cfg(unix)]
    let archive = Reader::open(source, password)?.context("unsupported RAR")?;
    #[cfg(unix)]
    if let [row] = archive.rows.as_slice()
        && !row.directory
        && archive.links.is_empty()
        && let Some(stage) = crate::workspace::single::start(parent, &row.name)?
    {
        let mut sink = Sink::new(Some(stage.path()), false);
        sink.synchronous();
        archive.visit(false, &mut sink)?;
        sink.finish()?;
        let path = crate::publish::directory(stage.path(), dest, smart, wrap)?;
        if smart {
            println!("OUTPUT {}", path.display());
        }
        return Ok(());
    }
    std::thread::scope(|scope| {
        let mut job = Some(std::thread::Builder::new().spawn_scoped(scope, || stage(parent))?);
        let tree = std::cell::OnceCell::new();
        let mut prepare = || -> Result<&Path> {
            if let Some(handle) = job.take() {
                let value = handle
                    .join()
                    .map_err(|_| anyhow::anyhow!("RAR workspace thread failed"))??;
                tree.set(value)
                    .map_err(|_| anyhow::anyhow!("duplicate RAR workspace"))?;
            }
            Ok(tree.get().context("missing RAR workspace")?.0.path())
        };
        #[cfg(not(unix))]
        let archive = Reader::open(source, password)?.context("unsupported RAR")?;
        let make_sink = |path| {
            #[allow(unused_mut)]
            let mut sink = Sink::new(Some(path), false);
            #[cfg(unix)]
            sink.synchronous();
            sink
        };
        if archive.links.is_empty() && !archive.rows.is_empty() {
            let mut sink = None;
            archive.native.visit(&archive.rows, None, |i, input| {
                if sink.is_none() {
                    sink = Some(make_sink(prepare()?));
                }
                let row = &archive.rows[i];
                sink.as_mut().context("missing RAR sink")?.entry(
                    &row.name,
                    row.directory,
                    row.size,
                    archive.details[i].1,
                    input,
                )
            })?;
            sink.context("missing RAR entries")?.finish()?;
        } else {
            let mut sink = make_sink(prepare()?);
            archive.visit(false, &mut sink)?;
            sink.finish()?;
        }
        let path = crate::publish::directory(prepare()?, dest, smart, wrap)?;
        #[cfg(windows)]
        if let Some((temp, guard)) = tree.into_inner() {
            drop(temp);
            crate::workspace::windows::finish_empty(guard);
        }
        if smart {
            println!("OUTPUT {}", path.display());
        }
        Ok(())
    })
}
