//! Проверки межпроцессного протокола. Запускают собранные бинарники без установленной Zyl.
use anyhow::Result;
use std::{
    fs,
    io::Write,
    path::Path,
    process::{Command, Output, Stdio},
};
fn run(path: &Path, args: &[&str], input: &[u8]) -> Result<Output> {
    let mut child = Command::new(env!("CARGO_BIN_EXE_zyl-rs"))
        .current_dir(path)
        .args(args)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()?;
    child.stdin.take().unwrap().write_all(input)?;
    let output = child.wait_with_output()?;
    assert!(
        output.status.success(),
        "{args:?} {}",
        String::from_utf8_lossy(&output.stderr)
    );
    Ok(output)
}
#[test]
fn desktop_protocol() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let p = tmp.path();
    fs::create_dir_all(p.join("source/sub"))?;
    fs::write(p.join("source/sub/a"), b"payload")?;
    fs::create_dir(p.join("sub"))?;
    fs::write(p.join("sub/a"), b"untouched")?;
    let msg = run(
        p,
        &[
            "pack",
            "-progress-files",
            "-progress",
            "-verify",
            "-j",
            "2",
            "-password",
            "--",
            "source",
            "a.zyl",
        ],
        b"test\n",
    )?;
    assert!(String::from_utf8(msg.stdout)?.contains("PROGRESS 100"));
    let data = run(
        p,
        &["catalog", "-viewer-dates", "-cp", "0", "--", "a.zyl"],
        b"test\n",
    )?;
    assert_eq!(&data.stdout[..8], b"ZYC2\x02\0\0\0");
    assert_eq!(
        run(p, &["read", "-cp", "0", "--", "a.zyl", "sub/a"], b"test\n")?.stdout,
        b"payload"
    );
    run(
        p,
        &[
            "extract",
            "-smart",
            "-cp",
            "0",
            "-progress",
            "--",
            "a.zyl",
            "out",
        ],
        b"test\n",
    )?;
    assert_eq!(fs::read(p.join("sub/a"))?, b"untouched");
    assert_eq!(fs::read(p.join("sub (2)/a"))?, b"payload");
    assert!(!fs::read_dir(p)?.any(|entry| {
        entry
            .unwrap()
            .file_name()
            .to_string_lossy()
            .starts_with(".zyl-work-")
    }));
    Ok(())
}
#[test]
fn manifests_and_streams() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let p = tmp.path();
    fs::create_dir(p.join("data"))?;
    fs::write(p.join("data/entry"), b"abc")?;
    let result = run(p, &["hash", "-create-manifest", "data"], b"")?;
    let values: serde_json::Value = serde_json::from_slice(&result.stdout)?;
    assert_eq!(
        values["entry"],
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
    );
    fs::write(p.join("manifest.json"), result.stdout)?;
    run(p, &["hash", "-manifest", "manifest.json", "data"], b"")?;
    for name in ["a.gz", "a.bz2", "a.zst", "a.xz", "a.lz4"] {
        run(p, &["compress", "data/entry", name], b"")?;
        let output = format!("{name}.out");
        run(p, &["decompress", name, &output], b"")?;
        assert_eq!(fs::read(p.join(output))?, b"abc")
    }
    Ok(())
}
#[cfg(windows)]
#[test]
fn encrypted_sfx() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let p = tmp.path();
    fs::write(p.join("entry"), b"archive payload")?;
    run(p, &["pack", "-password", "entry", "data.zyl"], b"test\n")?;
    run(p, &["sfx-zyl", "--", "data.zyl", "data.exe"], b"test\n")?;
    for (secret, ok) in [("incorrect", false), ("test", true)] {
        let mut child = Command::new(p.join("data.exe"))
            .current_dir(p)
            .args(["--extract-to", "out"])
            .stdin(Stdio::piped())
            .spawn()?;
        writeln!(child.stdin.take().unwrap(), "{secret}")?;
        assert_eq!(child.wait()?.success(), ok);
        assert_eq!(p.join("out").exists(), ok)
    }
    assert_eq!(fs::read(p.join("out/entry"))?, b"archive payload");
    Ok(())
}

fn job(path: &Path, args: &[&str]) -> Result<Output> {
    let mut c = Command::new(env!("CARGO_BIN_EXE_zyl-rs"))
        .current_dir(path)
        .arg("desktop-job")
        .args(args)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()?;
    let mut pipe = c.stdin.take().unwrap();
    if args[0] != "queue" {
        pipe.write_all(b"\n")?;
    }
    let result = c.wait_with_output()?;
    assert!(
        result.status.success(),
        "{}",
        String::from_utf8_lossy(&result.stderr)
    );
    Ok(result)
}
#[test]
fn queue_restart() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let p = tmp.path();
    let src = p.join("file");
    fs::write(&src, b"queue")?;
    let archive = p.join("a.zyl");
    let zip = p.join("b.zip");
    let out = p.join("out");
    let plan = serde_json::json!([
    {"operation":"pack","source":src,"output":archive},
    {"operation":"convert","source":archive,"output":zip},
    {"operation":"extract","source":zip,"output":out}
    ]);
    fs::write(p.join("jobs.json"), plan.to_string())?;
    job(p, &["queue", "jobs.json"])?;
    assert_eq!(fs::read(out.join("file"))?, b"queue");
    let result = job(p, &["queue", "jobs.json"])?;
    assert_eq!(String::from_utf8(result.stdout)?.matches("SKIP").count(), 3);
    job(p, &["test", "a.zyl"])?;
    Ok(())
}
#[test]
fn update_plan() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let p = tmp.path();
    fs::create_dir(p.join("in"))?;
    fs::write(p.join("in/b"), b"old")?;
    fs::write(p.join("in/c"), b"remove")?;
    run(p, &["pack", "in", "old.zip"], b"")?;
    fs::write(p.join("in/a"), b"add")?;
    fs::write(p.join("in/b"), b"new")?;
    fs::remove_file(p.join("in/c"))?;
    run(
        p,
        &[
            "compare", "-cp", "0", "-plan", "plan", "--", "old.zip", "in",
        ],
        b"",
    )?;
    fs::write(
        p.join("choice"),
        br#"{"Add":["a"],"Replace":["b"],"Delete":["c"]}"#,
    )?;
    run(
        p,
        &["update-zip", "old.zip", "in", "plan", "choice", "new.zip"],
        b"",
    )?;
    run(p, &["extract", "new.zip", "result"], b"")?;
    assert!(!p.join("result/c").exists());
    assert_eq!(fs::read(p.join("result/b"))?, b"new");
    fs::write(p.join("in/b"), b"changed")?;
    assert!(
        zyl_rs::zip_update::update(
            &p.join("old.zip"),
            &p.join("in"),
            &p.join("plan"),
            &p.join("choice"),
            &p.join("invalid.zip")
        )
        .is_err()
    );
    assert!(!p.join("invalid.zip").exists());
    Ok(())
}
