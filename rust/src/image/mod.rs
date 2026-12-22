//! Создание образов в закрытом каталоге на томе назначения. Внешнее
//! имя появляется только после успешной записи и синхронизации образа.
#[cfg_attr(windows, path = "compat_windows.rs")]
#[cfg_attr(unix, path = "compat_unix.rs")]
pub(crate) mod compat;
mod fat;
mod iso;
mod reader;
pub(crate) use reader::Image;
mod udif;
pub(crate) mod wim;
use anyhow::{Result, ensure};
use std::{
    io::{BufWriter, Write},
    path::Path,
};
pub(crate) fn supported(path: &Path) -> bool {
    path.extension()
        .is_some_and(|x| x.eq_ignore_ascii_case("iso") || x.eq_ignore_ascii_case("dmg"))
}
pub(crate) fn create(src: &Path, dest: &Path) -> Result<()> {
    let base = crate::parent(dest)?.canonicalize()?;
    ensure!(!base.starts_with(src.canonicalize()?) && !dest.try_exists()?);
    let workspace = crate::workspace::Workspace::start(&base)?;
    let stage = tempfile::tempdir_in(workspace.path())?;
    let dmg = dest
        .extension()
        .is_some_and(|x| x.eq_ignore_ascii_case("dmg"));
    let file = stage
        .path()
        .join(if dmg { "image.dmg" } else { "image.iso" });
    #[cfg(target_os = "macos")]
    if dmg {
        native(src, stage.path(), &file)?;
        return crate::publish::directory(&file, dest, false, false).map(|_| ());
    }
    let mut out = BufWriter::with_capacity(256 << 10, std::fs::File::create_new(&file)?);
    if dmg {
        udif::write(src, &mut out)?
    } else {
        iso::write(src, &mut out)?
    }
    out.flush()?;
    out.get_ref().sync_all()?;
    drop(out);
    crate::publish::directory(&file, dest, false, false)?;
    Ok(())
}
#[cfg(target_os = "macos")]
fn native(src: &Path, stage: &Path, file: &Path) -> Result<()> {
    use std::{fs, process::Command};
    let input = if src.is_file() {
        let folder = stage.join("source");
        fs::create_dir(&folder)?;
        let p = folder.join(src.file_name().ok_or_else(|| anyhow::anyhow!("filename"))?);
        if fs::hard_link(src, &p).is_err() {
            fs::copy(src, p)?;
        }
        folder
    } else {
        src.canonicalize()?
    };
    ensure!(
        Command::new("/usr/bin/hdiutil")
            .args([
                "create",
                "-quiet",
                "-format",
                "UDRO",
                "-fs",
                "HFS+",
                "-volname",
                "Zyl",
                "-srcfolder"
            ])
            .arg(input)
            .arg(file)
            .status()?
            .success(),
        "DMG creation failed"
    );
    ensure!(
        Command::new("/usr/bin/hdiutil")
            .args(["verify", "-quiet"])
            .arg(file)
            .status()?
            .success(),
        "invalid DMG"
    );
    Ok(())
}
