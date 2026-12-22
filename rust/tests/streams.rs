//! Проверка выборочного чтения контейнеров и отдельных файлов.
//! Ошибочный запрос не должен оставлять неполное дерево назначения.
use anyhow::Result;
use std::fs;
#[test]
fn selected() -> Result<()> {
    let base = tempfile::tempdir()?;
    let dir = base.path();
    let source = dir.join("src");
    fs::create_dir_all(source.join("sub"))?;
    fs::write(source.join("sub/a"), b"one")?;
    fs::write(source.join("skip"), b"two")?;
    let plan = dir.join("plan");
    for ext in ["zip", "7z", "tar.gz", "tar.xz", "tar.zst", "zyl"] {
        let target = dir.join(format!("a.{ext}"));
        let out = dir.join(ext);
        let password = matches!(ext, "zip" | "7z").then_some(&b"pass"[..]);
        zyl_rs::pack(&source, &target, 1, password)?;
        fs::write(&plan, br#"[{"name":"missing"}]"#)?;
        assert!(zyl_rs::jobs::selection(&target, &out, &plan, password).is_err());
        assert!(!out.exists());
        fs::write(&plan, br#"[{"name":"sub"}]"#)?;
        zyl_rs::jobs::selection(&target, &out, &plan, password)?;
        assert_eq!(fs::read(out.join("sub/a"))?, b"one");
        assert!(!out.join("skip").exists());
    }
    Ok(())
}
#[test]
fn standalone() -> Result<()> {
    let base = tempfile::tempdir()?;
    let dir = base.path();
    fs::write(dir.join("data"), b"sample")?;
    for ext in ["gz", "bz2", "lz4", "zst", "xz"] {
        let archive = dir.join(format!("data.{ext}"));
        zyl_rs::pack(&dir.join("data"), &archive, 1, None)?;
        let mut bytes = vec![];
        zyl_rs::viewer::read(&archive, "data", None, &mut bytes)?;
        assert_eq!(bytes, b"sample");
        zyl_rs::unpack(&archive, Some(&dir.join(ext)), false, None)?;
        assert_eq!(fs::read(dir.join(ext).join("data"))?, bytes);
    }
    Ok(())
}

#[test]
fn streaming_tar_targets() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let dir = tmp.path();
    let input = dir.join("input");
    fs::create_dir_all(input.join("空"))?;
    fs::write(input.join("empty"), [])?;
    let name = "a".repeat(145);
    let body = vec![0x81; 65537];
    fs::write(input.join(&name), &body)?;
    for source in ["zip", "7z", "tar.gz"] {
        let archive = dir.join(format!("source.{source}"));
        zyl_rs::pack(&input, &archive, 1, None)?;
        for target in ["tar", "tar.gz", "tar.bz2", "tar.xz", "tar.zst", "tar.lz4"] {
            let dest = dir.join(format!("{source}.{target}"));
            zyl_rs::jobs::convert(&archive, &dest, 1, None, true)?;
            let output = dir.join(format!("out-{source}-{target}"));
            zyl_rs::unpack(&dest, Some(&output), false, None)?;
            assert!(output.join("空").is_dir());
            assert_eq!(fs::metadata(output.join("empty"))?.len(), 0);
            assert_eq!(fs::read(output.join(&name))?, body);
        }
    }
    Ok(())
}

#[test]
fn catalog_distinguishes_empty_files_from_links() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let input = tmp.path().join("input");
    fs::create_dir(&input)?;
    fs::write(input.join("a"), [])?;
    fs::hard_link(input.join("a"), input.join("b"))?;
    #[cfg(unix)]
    std::os::unix::fs::symlink("a", input.join("c"))?;
    let archive = tmp.path().join("links.zyl");
    zyl_rs::pack(&input, &archive, 1, None)?;
    let entries = serde_json::to_value(zyl_rs::catalog::list(&archive, None)?)?;
    assert!(entries[0].get("special").is_none());
    assert_eq!(entries[1]["special"], "hardlink");
    #[cfg(unix)]
    assert_eq!(entries[2]["special"], "symlink");
    Ok(())
}

#[test]
fn converted_file_times() -> Result<()> {
    use std::time::{Duration, UNIX_EPOCH};
    let root = tempfile::tempdir()?;
    let dir = root.path();
    let src = dir.join("input");
    fs::create_dir(&src)?;
    let stamp = UNIX_EPOCH + Duration::from_secs(1_680_456_780);
    let path = src.join("file.txt");
    fs::write(&path, b"contents")?;
    fs::File::options()
        .write(true)
        .open(path)?
        .set_modified(stamp)?;
    for source in ["zip", "7z", "tar"] {
        let archive = dir.join(format!("src.{source}"));
        zyl_rs::pack(&src, &archive, 1, None)?;
        for target in ["zip", "7z", "tar.gz"] {
            let converted = dir.join(format!("{source}.{target}"));
            zyl_rs::jobs::convert(&archive, &converted, 1, None, true)?;
            let out = dir.join(format!("out-{source}-{target}"));
            zyl_rs::unpack(&converted, Some(&out), false, None)?;
            let file = out.join("file.txt");
            assert_eq!(fs::read(&file)?, b"contents");
            assert_eq!(
                fs::metadata(file)?.modified()?,
                stamp,
                "{source} -> {target}"
            );
        }
    }
    Ok(())
}

#[test]
fn append_seven_without_overwriting_existing_files() -> Result<()> {
    for password in [None, Some(&b"secret"[..])] {
        let temp = tempfile::tempdir()?;
        let root = temp.path();
        let src = root.join("old");
        let extra = root.join("new");
        let archive = root.join("original.7z");
        let target = root.join("updated.7z");
        let out = root.join("out");
        fs::create_dir_all(src.join("dir"))?;
        fs::create_dir_all(extra.join("dir/empty"))?;
        fs::write(src.join("dir/one"), b"original")?;
        fs::write(extra.join("dir/one"), b"ignored")?;
        fs::write(extra.join("dir/новый"), b"added")?;
        zyl_rs::pack_seven(&src, &archive, 1, password, true, None)?;
        let before = fs::read(&archive)?;
        if password.is_some() {
            assert!(zyl_rs::add_members(&archive, &extra, &target, Some(b"wrong")).is_err());
            assert!(!target.exists());
        }
        zyl_rs::add_members(&archive, &extra, &target, password)?;
        assert!(zyl_rs::add_members(&archive, &extra, &target, password).is_err());
        zyl_rs::unpack(&target, Some(&out), false, password)?;
        assert_eq!(fs::read(out.join("dir/one"))?, b"original");
        assert_eq!(fs::read(out.join("dir/новый"))?, b"added");
        assert!(out.join("dir/empty").is_dir());
        assert_eq!(before, fs::read(&archive)?);
    }
    Ok(())
}
