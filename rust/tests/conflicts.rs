//! Проверка протокола конфликтов при слиянии с существующим деревом.
//! Тестовый клиент сохраняет stdin открытым до окончания задания.
#![cfg(unix)]
use anyhow::{Result, ensure};
use std::{
    fs,
    io::Write,
    process::{Command, Stdio},
};
#[test]
fn existing_tree() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let root = tmp.path();
    let src = root.join("data");
    let archive = root.join("input.zyl");
    let dest = root.join("target");
    fs::create_dir_all(src.join("sub"))?;
    fs::create_dir_all(dest.join("sub"))?;
    for name in ["a", "b"] {
        fs::write(src.join("sub").join(name), b"new")?;
        fs::write(dest.join("sub").join(name), b"old")?;
    }
    zyl_rs::pack(&src, &archive, 5, None)?;
    let run = |policy: &str, answer: &str| -> Result<std::process::Output> {
        let mut child = Command::new(env!("CARGO_BIN_EXE_zyl-rs"))
            .args(["desktop-job", "extract"])
            .arg(&archive)
            .arg(&dest)
            .env("ZYL_ROOT", "UseArchiveName")
            .env("ZYL_GTK4", "1")
            .env("ZYL_CONFLICT", policy)
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::piped())
            .spawn()?;
        let mut pipe = child.stdin.take().unwrap();
        pipe.write_all(format!("\n{answer}").as_bytes())?;
        Ok(child.wait_with_output()?)
    };
    ensure!(run("ConflictSkip", "")?.status.success());
    let out = run("ConflictAsk", "ConflictBoth ALL\n")?;
    ensure!(out.status.success(), "{out:?}");
    assert_eq!(
        String::from_utf8(out.stdout)?.matches("CONFLICT ").count(),
        1
    );
    assert_eq!(fs::read(dest.join("sub/a"))?, b"old");
    assert_eq!(fs::read(dest.join("sub/b (2)"))?, b"new");
    ensure!(run("ConflictReplace", "")?.status.success());
    assert_eq!(fs::read(dest.join("sub/b"))?, b"new");
    fs::rename(dest.join("sub"), root.join("outside"))?;
    fs::write(root.join("outside/a"), b"untouched")?;
    std::os::unix::fs::symlink(root.join("outside"), dest.join("sub"))?;
    ensure!(!run("ConflictReplace", "")?.status.success());
    assert_eq!(fs::read(root.join("outside/a"))?, b"untouched");
    Ok(())
}
