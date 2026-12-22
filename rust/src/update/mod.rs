//! Протокол обновлений GTK и AppKit. Фоновый агент владеет отдельной
//! блокировкой, ждёт окончания операций и публикует статус атомарно.
mod activate;
#[cfg(test)]
mod activation_test;
mod release;
use anyhow::{Context, Result, bail, ensure};
use std::{
    fs::{self, File},
    io::Write,
    os::unix::fs::OpenOptionsExt,
    path::{Path, PathBuf},
    time::Duration,
};

fn lock(dir: &Path, key: &str) -> Result<File> {
    Ok(File::options()
        .read(true)
        .write(true)
        .create(true)
        .truncate(false)
        .mode(0o600)
        .custom_flags(libc::O_NOFOLLOW)
        .open(dir.join(key))?)
}
fn state(dir: &Path, key: &str, text: &str) -> Result<()> {
    let mut temp = tempfile::NamedTempFile::new_in(dir)?;
    temp.write_all(text.as_bytes())?;
    temp.persist(dir.join(key))?;
    Ok(())
}
fn exclusive(file: &File) -> Result<bool> {
    match file.try_lock() {
        Ok(()) => Ok(true),
        Err(fs::TryLockError::WouldBlock) => Ok(false),
        Err(fs::TryLockError::Error(e)) => Err(e.into()),
    }
}
fn cache() -> Result<PathBuf> {
    let home = std::env::var_os("HOME").context("missing home")?;
    let dir = if cfg!(target_os = "macos") {
        Path::new(&home).join("Library/Caches")
    } else {
        std::env::var_os("XDG_CACHE_HOME")
            .map(PathBuf::from)
            .filter(|p| p.is_absolute())
            .unwrap_or_else(|| Path::new(&home).join(".cache"))
    };
    Ok(dir.join("zyl-updates"))
}
/// Удерживает активную установку до выхода CLI. Недоступный кеш не
/// блокирует операции с архивами в средах только для чтения.
pub fn activity() -> Option<Vec<File>> {
    let dir = cache().ok()?;
    fs::create_dir_all(&dir).ok()?;
    ["activity", "work"]
        .iter()
        .map(|name| {
            let file = lock(&dir, name).ok()?;
            file.lock_shared().ok()?;
            Some(file)
        })
        .collect()
}
fn background(dir: &Path, target: &Path, manual: bool) -> Result<()> {
    ensure!(
        dir.canonicalize()? == cache()?.canonicalize()? && dir.symlink_metadata()?.is_dir(),
        "invalid cache"
    );
    let worker = lock(dir, "worker")?;
    if !exclusive(&worker)? {
        return Ok(());
    }
    let stamp = dir.join("last-check");
    if !manual
        && stamp
            .metadata()
            .and_then(|m| m.modified())
            .is_ok_and(|time| {
                time.elapsed()
                    .is_ok_and(|age| age < Duration::from_secs(86400))
            })
    {
        return Ok(());
    }
    state(
        dir,
        "last-check",
        option_env!("ZYL_PRODUCT_VERSION").context("missing version")?,
    )?;
    let status = |s| state(dir, "status", s);
    let update = || -> Result<()> {
        status("checking")?;
        let Some((tag, asset)) = release::latest()? else {
            return status("current");
        };
        status("downloading")?;
        let stage = tempfile::tempdir_in(dir)?;
        let package = stage.path().join(&asset.name);
        let activity = lock(dir, "activity")?;
        let work = lock(dir, "work")?;
        while !exclusive(&work)? {
            if !manual && dir.join("disabled").try_exists()? {
                return status("idle");
            }
            std::thread::sleep(Duration::from_secs(1))
        }
        work.unlock()?;
        asset.download(&package)?;
        status("ready")?;
        loop {
            if !manual && dir.join("disabled").try_exists()? {
                return status("idle");
            }
            if exclusive(&activity)? {
                break;
            }
            std::thread::sleep(Duration::from_secs(1))
        }
        activate::install(&package, target, &tag)?;
        status("activated")
    };
    update().inspect_err(|_| {
        if let Err(e) = status("failed") {
            eprintln!("{e}")
        }
    })
}
/// Возвращает Some только для команд обновления. Неверная версия,
/// размер либо SHA-256 прерывают установку до смены приложения.
pub fn dispatch(args: &[String]) -> Option<Result<()>> {
    let (name, rest) = args.split_first()?;
    if !matches!(
        name.as_str(),
        "update-info" | "update-download" | "background-update" | "install-mac" | "fetch-release"
    ) {
        return None;
    }
    Some((|| -> Result<()> {
        if name == "background-update" {
            let [dir, target, flags @ ..] = rest else {
                bail!("missing arguments")
            };
            ensure!(flags.is_empty() || flags == ["manual"]);
            return background(Path::new(dir), Path::new(target), !flags.is_empty());
        }
        let latest = release::latest()?;
        if rest.is_empty() && name == "fetch-release" || rest.len() == 1 && name == "update-info" {
            if let Some((tag, asset)) = latest {
                print!("{tag} {}", asset.digest()?)
            }
            return Ok(());
        }
        let (tag, asset) = latest.context("no update")?;
        match rest {
            [v, path]
                if v == &tag && matches!(name.as_str(), "fetch-release" | "update-download") =>
            {
                asset.download(Path::new(path))
            }
            #[cfg(target_os = "macos")]
            [pkg, bundle, v, digest]
                if name == "install-mac" && v == &tag && digest == asset.digest()? =>
            {
                let temp = tempfile::tempdir()?;
                let file = temp.path().join(&asset.name);
                asset.stage(Path::new(pkg), &file)?;
                activate::install(&file, Path::new(bundle), v)
            }
            _ => bail!("release changed or invalid arguments"),
        }
    })())
}
