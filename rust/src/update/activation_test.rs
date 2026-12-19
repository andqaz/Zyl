//! Проверка переключения версии только на временных пакетах. Тест не
//! скачивает выпуск и не обращается к системному каталогу приложений.
use anyhow::{Result, ensure};
use std::{fs, process::Command};

#[cfg(target_os = "linux")]
#[test]
#[ignore = "requires ZYL_TEST_RELEASE_CORE and packaging tools"]
fn private_deb() -> Result<()> {
    let core = std::env::var_os("ZYL_TEST_RELEASE_CORE").expect("ZYL_TEST_RELEASE_CORE");
    let temp = tempfile::tempdir()?;
    let root = temp.path();
    let version = option_env!("ZYL_PRODUCT_VERSION").unwrap();
    let tree = root.join("package");
    let contents = tree.join("usr/lib/zyl");
    fs::create_dir_all(&contents)?;
    fs::create_dir(tree.join("DEBIAN"))?;
    fs::write(
        tree.join("DEBIAN/control"),
        format!(
            "Package: zyl-test\nVersion: {version}\nArchitecture: all\nMaintainer: Test <test@example.org>\nDescription: Local Zyl test\n"
        ),
    )?;
    fs::copy(&core, contents.join("zyl"))?;
    fs::copy(&core, contents.join("Zyl"))?;
    let pkg = root.join("release.deb");
    ensure!(
        Command::new("/usr/bin/dpkg-deb")
            .arg("--build")
            .arg(tree)
            .arg(&pkg)
            .status()?
            .success()
    );
    let home = root.join("home");
    let current = home.join("zyl/versions/current");
    assert!(super::activate::install_at(&pkg, &home, "v0.0.0").is_err());
    assert!(!current.exists());
    super::activate::install_at(&pkg, &home, &format!("v{version}"))?;
    assert_eq!(fs::read_link(&current)?, std::path::Path::new(version));
    assert_eq!(fs::read(current.join("zyl"))?, fs::read(core)?);
    Ok(())
}

#[cfg(target_os = "macos")]
#[test]
#[ignore = "requires ZYL_TEST_RELEASE_CORE and packaging tools"]
fn private_dmg() -> Result<()> {
    let core = std::env::var_os("ZYL_TEST_RELEASE_CORE").expect("ZYL_TEST_RELEASE_CORE");
    let temp = tempfile::tempdir()?;
    let root = temp.path().canonicalize()?;
    let target = root.join("Zyl.app");
    let input = root.join("input");
    let fresh = input.join("Zyl.app");
    for (path, version) in [
        (&target, option_env!("ZYL_PRODUCT_VERSION").unwrap()),
        (&fresh, "9.9.9"),
    ] {
        fs::create_dir_all(path.join("Contents/MacOS"))?;
        fs::copy(&core, path.join("Contents/MacOS/zyl"))?;
        fs::write(
            path.join("Contents/Info.plist"),
            format!(
                r#"<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict><key>CFBundleIdentifier</key><string>io.github.andqaz.Zyl</string><key>CFBundleExecutable</key><string>zyl</string><key>CFBundlePackageType</key><string>APPL</string><key>CFBundleShortVersionString</key><string>{version}</string></dict></plist>"#
            ),
        )?;
        ensure!(
            Command::new("/usr/bin/codesign")
                .args(["--force", "--sign", "-"])
                .arg(path)
                .status()?
                .success()
        );
    }
    let pkg = root.join("release.dmg");
    ensure!(
        Command::new("/usr/bin/hdiutil")
            .args([
                "create",
                "-quiet",
                "-format",
                "UDRO",
                "-fs",
                "HFS+",
                "-srcfolder"
            ])
            .arg(input)
            .arg(&pkg)
            .status()?
            .success()
    );
    assert!(super::activate::install(&pkg, &target, "v9.9.8").is_err());
    super::activate::install(&pkg, &target, "v9.9.9")?;
    assert_eq!(
        fs::read(target.join("Contents/Info.plist"))?,
        fs::read(fresh.join("Contents/Info.plist"))?
    );
    Ok(())
}
