//! Повторяемые задания архиватора. Публикуются только полные проверенные результаты.
//! Метки задач совместимы с очередью AppKit и GTK, пароли в план не записываются.
use anyhow::{Context, Result, ensure};
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use std::{
    fs::{self, File},
    io::Read,
    path::Path,
};
#[derive(Deserialize, Serialize)]
#[serde(rename_all = "PascalCase", deny_unknown_fields)]
struct Task {
    #[serde(alias = "operation")]
    operation: String,
    #[serde(alias = "source")]
    source: String,
    #[serde(alias = "output")]
    output: String,
}
fn marker(task: &Task) -> Result<String> {
    let json = serde_json::to_string(task)?
        .replace('&', "\\u0026")
        .replace('<', "\\u003c")
        .replace('>', "\\u003e")
        .replace('\u{2028}', "\\u2028")
        .replace('\u{2029}', "\\u2029");
    Ok(format!("{:x}", Sha256::digest(json.as_bytes())))
}
/// Создаёт ZYL для графического задания. При перезапуске параметры сверяются
/// с журналом, а незнакомые рабочие каталоги никогда не перезаписываются.
pub fn snapshot(
    source: &Path,
    output: &Path,
    level: i32,
    password: Option<&[u8]>,
    volume: u64,
    solid: bool,
    parity: Option<usize>,
) -> Result<()> {
    let mut checkpoint = output.as_os_str().to_owned();
    checkpoint.push(".partial-rs");
    let resume = Path::new(&checkpoint).try_exists()?;
    let options = crate::session::Options {
        level,
        solid: solid && level > 0,
        binary: solid && level == 9,
        dense: false,
        volume,
        parity,
        verify: true,
        resume,
    };
    crate::session::create(source, output, options, password)?;
    Ok(())
}
/// Выполняет независимые задачи из локального JSON. При ошибке остальные задачи продолжаются.
/// Готовые результаты сохраняются, частичные результаты отменяются.
pub fn queue(path: &Path) -> Result<()> {
    let plan = File::open(path)?;
    plan.try_lock()?;
    ensure!(plan.metadata()?.len() <= 4 << 20);
    let tasks: Vec<Task> = serde_json::from_reader((&plan).take((4 << 20) + 1))?;
    ensure!(!tasks.is_empty());
    let mut dir = path.as_os_str().to_owned();
    dir.push(".done");
    let state = Path::new(&dir);
    if !state.try_exists()? {
        fs::create_dir(state)?
    }
    ensure!(fs::symlink_metadata(state)?.is_dir());
    let mut failed = 0;
    for (i, task) in tasks.iter().enumerate() {
        crate::control::checkpoint()?;
        let done = state.join(marker(task)?);
        let output = Path::new(&task.output);
        if done.try_exists()? {
            ensure!(
                done.symlink_metadata()?.is_dir() && output.try_exists()?,
                "missing completed output"
            );
            println!("SKIP {i}");
            continue;
        }
        let source = Path::new(&task.source);
        ensure!(source.is_absolute() && output.is_absolute());
        let result = match task.operation.as_str() {
            "pack"
                if output
                    .extension()
                    .is_some_and(|v| v.eq_ignore_ascii_case("zyl")) =>
            {
                snapshot(source, output, 5, None, 0, false, None)
            }
            "pack" | "convert" => convert(source, output, 5, None, task.operation == "convert"),
            "extract" => crate::unpack(source, Some(output), false, None),
            _ => Err(anyhow::anyhow!("unsupported operation")),
        };
        if let Err(err) = result {
            eprintln!("FAILED {i}: {err}");
            failed += 1;
            continue;
        }
        fs::create_dir(done)?;
        println!("DONE {i}")
    }
    ensure!(failed == 0, "{failed} failed jobs");
    Ok(())
}
/// Проверяет результат конвертации до публикации. Все промежуточные файлы принадлежат заданию.
pub fn convert(
    src: &Path,
    dest: &Path,
    level: i32,
    password: Option<&[u8]>,
    decode: bool,
) -> Result<()> {
    let parent = crate::parent(dest)?.canonicalize()?;
    ensure!(!dest.try_exists()? && !parent.starts_with(src.canonicalize()?));
    let ws = crate::workspace::Workspace::start(&parent)?;
    let stage = tempfile::tempdir_in(ws.path())?;
    if decode && crate::repack::convert(src, dest, level, stage.path(), password)? {
        return Ok(());
    }
    let input = stage.path().join("input");
    let source = if decode {
        crate::unpack(src, Some(&input), false, password)?;
        input.as_path()
    } else {
        src
    };
    let candidate = stage.path().join(dest.file_name().context("output name")?);
    let out = stage.path().join("packed");
    fs::create_dir(&out)?;
    let file = out.join(candidate.file_name().context("output name")?);
    crate::pack(source, &file, level, password)?;
    crate::unpack(&file, None, false, password)?;
    crate::publish::directory(&file, dest, false, false)?;
    Ok(())
}
/// Сохраняет одну запись без замены файла назначения или выводит ошибку проверки.
pub fn save_entry(src: &Path, dest: &Path, name: &str, password: Option<&[u8]>) -> Result<()> {
    save_bounded(src, dest, name, password, u64::MAX)
}
/// Ограничивает объём вложенного архива до публикации. Временный файл
/// автоматически удаляется при превышении лимита или ошибке чтения.
pub fn nested(src: &Path, dest: &Path, name: &str, password: Option<&[u8]>) -> Result<()> {
    save_bounded(src, dest, name, password, 256 << 20)
}
struct Limited<'a> {
    file: &'a mut File,
    left: u64,
}
impl std::io::Write for Limited<'_> {
    fn write(&mut self, data: &[u8]) -> std::io::Result<usize> {
        if data.len() as u64 > self.left {
            return Err(std::io::Error::other("nested archive too large"));
        }
        let count = self.file.write(data)?;
        self.left -= count as u64;
        Ok(count)
    }
    fn flush(&mut self) -> std::io::Result<()> {
        self.file.flush()
    }
}
fn save_bounded(
    src: &Path,
    dest: &Path,
    name: &str,
    password: Option<&[u8]>,
    limit: u64,
) -> Result<()> {
    let mut temp = tempfile::NamedTempFile::new_in(crate::parent(dest)?)?;
    crate::viewer::read(
        src,
        name,
        password,
        &mut Limited {
            file: temp.as_file_mut(),
            left: limit,
        },
    )?;
    temp.as_file().sync_all()?;
    temp.persist_noclobber(dest)?;
    Ok(())
}
#[derive(Deserialize)]
struct Member {
    #[serde(alias = "Name")]
    name: String,
}
#[cfg(unix)]
mod merge;
#[cfg(unix)]
pub use merge::extract;
/// Извлекает явно выбранные элементы ZYL или копирует поддеревья из проверенного контейнера.
pub fn selection(src: &Path, dest: &Path, manifest: &Path, password: Option<&[u8]>) -> Result<()> {
    let rows: Vec<Member> = serde_json::from_reader(File::open(manifest)?.take(8 << 20))?;
    let mut names = rows
        .into_iter()
        .map(|r| r.name.trim_end_matches('/').to_owned())
        .collect::<Vec<_>>();
    ensure!(!names.is_empty());
    let archive = if src.extension().is_some_and(|s| s == "001") {
        src.with_extension("")
    } else {
        src.to_owned()
    };
    if archive
        .extension()
        .is_some_and(|s| s.eq_ignore_ascii_case("zyl"))
    {
        return crate::catalog::extract(src, dest, &names, password);
    }
    let ws = crate::workspace::Workspace::start(crate::parent(dest)?)?;
    let stage = tempfile::tempdir_in(ws.path())?;
    let root = stage.path();
    let wanted = names.drain(..).collect::<std::collections::HashSet<_>>();
    for name in &wanted {
        for part in name.split('/') {
            crate::validate(part)?
        }
    }
    if crate::containers::standalone(src) {
        ensure!(wanted.len() == 1 && password.is_none());
        let key = wanted.iter().next().context("empty selection")?;
        crate::viewer::read(src, key, None, &mut File::create_new(root.join(key))?)?;
    } else {
        let mut found = std::collections::HashSet::new();
        crate::repack::visit(src, password, |name, dir, size, meta, reader| {
            crate::control::checkpoint()?;
            let mut keep = false;
            for key in std::iter::once(name).chain(name.match_indices('/').map(|(i, _)| &name[..i]))
            {
                if let Some(request) = wanted.get(key) {
                    found.insert(request);
                    keep = true;
                }
            }
            if !keep {
                std::io::copy(reader, &mut std::io::sink())?;
            } else {
                let target = root.join(name);
                if dir {
                    fs::create_dir_all(target)?;
                } else {
                    fs::create_dir_all(crate::parent(&target)?)?;
                    let mut output = File::create_new(target)?;
                    ensure!(std::io::copy(reader, &mut output)? == size);
                    meta.stamp(&output)?;
                }
            }
            Ok(())
        })?;
        ensure!(wanted.len() == found.len(), "missing selection");
    }
    crate::publish::directory(root, dest, false, false)?;
    Ok(())
}
