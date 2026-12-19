//! Активация уже проверенного пакета без прав администратора.
//! До переключения версии проверяет содержимое во временном каталоге.
use anyhow::{Context, Result, ensure};
use std::{path::Path, process::Command};

#[cfg(target_os = "linux")]
pub(super) fn install(pkg: &Path, _target: &Path, tag: &str) -> Result<()> {
    let root = std::env::var_os("XDG_DATA_HOME")
        .map(std::path::PathBuf::from)
        .filter(|p| p.is_absolute())
        .or_else(|| std::env::var_os("HOME").map(|p| Path::new(&p).join(".local/share")))
        .context("no data directory")?;
    install_at(pkg, &root, tag)
}
#[cfg(target_os = "linux")]
pub(super) fn install_at(pkg: &Path, root: &Path, tag: &str) -> Result<()> {
    use std::{
        fs,
        os::unix::fs::{PermissionsExt, symlink},
    };
    let base = root.join("zyl/versions");
    fs::create_dir_all(&base)?;
    ensure!(base.symlink_metadata()?.is_dir());
    let stage = tempfile::tempdir_in(&base)?;
    ensure!(
        Command::new("/usr/bin/dpkg-deb")
            .arg("-x")
            .arg(pkg)
            .arg(stage.path())
            .status()?
            .success(),
        "DEB unpack failed"
    );
    let fresh = stage.path().join("usr/lib/zyl");
    let real = fresh.canonicalize()?;
    ensure!(real == stage.path().canonicalize()?.join("usr/lib/zyl"));
    for name in ["zyl", "Zyl"] {
        let path = fresh.join(name);
        let meta = path.metadata()?;
        ensure!(
            meta.is_file()
                && meta.permissions().mode() & 0o111 != 0
                && path.canonicalize()?.starts_with(&real),
            "invalid executable"
        );
    }
    let version = tag.strip_prefix('v').context("invalid tag")?;
    let output = Command::new(fresh.join("zyl")).arg("--version").output()?;
    ensure!(
        output.status.success()
            && std::str::from_utf8(&output.stdout)?.trim() == format!("Zyl {version}"),
        "DEB version mismatch"
    );
    let current = base.join("current");
    let link = stage.path().join("active");
    symlink(version, &link)?;
    let dest = base.join(version);
    if let Ok(meta) = current.symlink_metadata() {
        ensure!(meta.is_symlink(), "invalid active version");
        if fs::read_link(&current)? == Path::new(version) {
            return Ok(());
        }
    }
    // Сохраняем предыдущую установленную версию для ручного отката.
    crate::publish::directory(&fresh, &dest, false, false)?;
    if let Err(error) = fs::rename(link, current) {
        fs::rename(dest, fresh).context("rollback failed")?;
        return Err(error.into());
    }
    Ok(())
}

#[cfg(target_os = "macos")]
fn property(bundle: &Path, key: &str) -> Result<String> {
    let output = Command::new("/usr/libexec/PlistBuddy")
        .arg("-c")
        .arg(format!("Print :{key}"))
        .arg(bundle.join("Contents/Info.plist"))
        .output()?;
    ensure!(output.status.success(), "missing bundle info");
    Ok(String::from_utf8(output.stdout)?.trim().to_owned())
}
#[cfg(target_os = "macos")]
pub(super) fn install(pkg: &Path, target: &Path, tag: &str) -> Result<()> {
    use rustix::fs::{CWD, RenameFlags, renameat_with};
    const ID: &str = "io.github.andqaz.Zyl";
    let installed = option_env!("ZYL_PRODUCT_VERSION").context("missing version")?;
    ensure!(
        target.is_absolute()
            && target.extension().is_some_and(|x| x == "app")
            && target.symlink_metadata()?.is_dir()
    );
    let verify = || -> Result<()> {
        ensure!(
            property(target, "CFBundleIdentifier")? == ID
                && property(target, "CFBundleShortVersionString")? == installed,
            "unexpected target"
        );
        Ok(())
    };
    verify()?;
    let stage = tempfile::tempdir_in(crate::parent(target)?)?;
    let fresh = stage.path().join("Zyl.app");
    // Каталог монтирования нельзя удалять рекурсивно при отказе detach.
    let mount = tempfile::tempdir()?.keep();
    let attach = Command::new("/usr/bin/hdiutil")
        .args(["attach", "-readonly", "-nobrowse", "-mountpoint"])
        .arg(&mount)
        .arg(pkg)
        .status();
    if !matches!(attach,Ok(s) if s.success()) {
        std::fs::remove_dir(&mount)?;
        anyhow::bail!("mount failed");
    }
    let copy = Command::new("/usr/bin/ditto")
        .arg(mount.join("Zyl.app"))
        .arg(&fresh)
        .status();
    ensure!(
        Command::new("/usr/bin/hdiutil")
            .arg("detach")
            .arg(&mount)
            .status()?
            .success(),
        "detach failed"
    );
    if mount.try_exists()? {
        std::fs::remove_dir(&mount)?
    }
    ensure!(copy?.success() && fresh.symlink_metadata()?.is_dir());
    ensure!(
        property(&fresh, "CFBundleIdentifier")? == ID
            && format!("v{}", property(&fresh, "CFBundleShortVersionString")?) == tag
    );
    ensure!(
        Command::new("/usr/bin/codesign")
            .args(["--verify", "--strict", "--deep"])
            .arg(&fresh)
            .status()?
            .success(),
        "signature verification failed"
    );
    verify()?;
    renameat_with(CWD, &fresh, CWD, target, RenameFlags::EXCHANGE)?;
    Ok(())
}
