//! Сквозные проверки протокола выбора файлов, пакетной записи и Quick Look.
//! Временные деревья изолированы, после отказа исходный файл должен совпадать побайтно.
use anyhow::{Result, ensure};
use std::{
    fs,
    path::Path,
    process::{Command, Stdio},
};
fn run(mode: &str, src: &Path, target: &Path, success: bool) -> Result<()> {
    use std::io::Write;
    let mut child = Command::new(env!("CARGO_BIN_EXE_zyl-rs"))
        .args(["desktop-job", mode])
        .arg(src)
        .arg(target)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()?;
    let mut owner = child.stdin.take().unwrap();
    owner.write_all(b"\n")?;
    let out = child.wait_with_output()?;
    ensure!(out.status.success() == success, "{mode}: {:?}", out);
    Ok(())
}
#[test]
fn desktop_edits() -> Result<()> {
    let d = tempfile::tempdir()?;
    let r = d.path();
    let folder = r.join("folder");
    fs::create_dir(&folder)?;
    fs::write(folder.join("data"), b"body")?;
    let note = r.join("note");
    fs::write(&note, b"message")?;
    let plan = r.join("plan");
    run("manifest", &folder, &plan, true)?;
    run("audit", &folder, &plan, true)?;
    for ext in ["zyl", "zip", "7z", "tar.gz"] {
        let a = r.join(format!("test.{ext}"));
        fs::write(
            &plan,
            serde_json::to_vec(
                &serde_json::json!([{"Op":"add","Name":"dir","Target":folder},{"Op":"add","Name":"n","Target":note}]),
            )?,
        )?;
        run("pack-list", &plan, &a, true)?;
        let raw = fs::read(&a)?;
        fs::write(&plan, br#"[{"op":"delete","name":"../note"}]"#)?;
        run("batch", &a, &plan, false)?;
        assert_eq!(raw, fs::read(&a)?);
        fs::write(&plan,br#"[{"op":"rename","name":"dir","target":"docs"},{"op":"copy","name":"n","target":"docs/copy"},{"op":"delete","name":"n"}]"#)?;
        run("batch", &a, &plan, true)?;
        let out = r.join(ext);
        zyl_rs::unpack(&a, Some(&out), false, None)?;
        assert_eq!(fs::read(out.join("docs/data"))?, b"body");
        assert_eq!(fs::read(out.join("docs/copy"))?, b"message");
        assert!(!out.join("n").exists());
        if ext == "zyl" || ext == "tar.gz" {
            let mut bytes = 0;
            zyl_rs::preview::visit(&a, |_, size, _| {
                bytes += size;
                Ok(())
            })?;
            assert_eq!(bytes, 11);
            assert!(zyl_rs::preview::visit(&a, |_, _, _| anyhow::bail!("cancel")).is_err());
        }
    }
    Ok(())
}

#[test]
fn explicit_seven_layout() -> Result<()> {
    use seven::{ArchiveReader, Password};
    let temp = tempfile::tempdir()?;
    let src = temp.path().join("src");
    fs::create_dir(&src)?;
    for name in ["a", "b", "c"] {
        fs::write(src.join(name), b"ababa")?;
    }
    for (level, flag, count) in [("1", "-solid=false", 3), ("5", "-solid", 1)] {
        let dest = temp.path().join(format!("{level}.7z"));
        ensure!(
            Command::new(env!("CARGO_BIN_EXE_zyl-rs"))
                .args(["pack", "-level", level, flag, "-verify"])
                .arg(&src)
                .arg(&dest)
                .status()?
                .success()
        );
        let reader = ArchiveReader::new(fs::File::open(dest)?, Password::empty())?;
        assert_eq!(reader.archive().blocks.len(), count);
    }
    Ok(())
}
