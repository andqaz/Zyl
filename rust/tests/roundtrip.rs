//! Проверки внешнего API, сохранности данных и отсутствия частичных результатов.
use anyhow::Result;
use std::{fs, path::Path};
fn fixture(root: &Path) -> Result<()> {
    fs::create_dir_all(root.join("папка/空"))?;
    fs::write(root.join("папка/текст.txt"), "Казахский · Қазақша · 日本語")?;
    fs::write(root.join("empty"), [])?;
    Ok(())
}
#[test]
fn containers() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let src = tmp.path().join("data");
    fixture(&src)?;
    for ext in [
        "zyl", "zip", "7z", "tar", "tar.gz", "tar.bz2", "tar.xz", "tar.zst", "tar.lz4",
    ] {
        let file = tmp.path().join(format!("test.{ext}"));
        let out = tmp.path().join(ext);
        zyl_rs::pack(&src, &file, 1, None)?;
        zyl_rs::unpack(&file, Some(&out), false, None)?;
        assert!(out.join("папка/空").is_dir(), "{ext}");
        assert_eq!(fs::read(out.join("empty"))?, b"");
        assert_eq!(
            fs::read(out.join("папка/текст.txt"))?,
            fs::read(src.join("папка/текст.txt"))?
        );
        assert!(zyl_rs::unpack(&file, Some(&out), false, None).is_err());
        assert!(zyl_rs::pack(&src, &file, 5, None).is_err());
    }
    Ok(())
}
#[test]
fn corruption() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let src = tmp.path().join("data");
    fixture(&src)?;
    let f = tmp.path().join("test.zyl");
    let out = tmp.path().join("out");
    zyl_rs::pack(&src, &f, 0, None)?;
    let data = fs::read(&f)?;
    for i in 0..data.len() {
        let mut b = data.clone();
        b[i] ^= 1;
        fs::write(&f, b)?;
        assert!(
            zyl_rs::unpack(&f, Some(&out), false, None).is_err(),
            "corruption at {i}"
        );
        assert!(!out.exists())
    }
    Ok(())
}
#[test]
fn encrypted_blocks() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let src = tmp.path().join("data");
    fixture(&src)?;
    let mut state = 1u32;
    let block = (0..1 << 20)
        .map(|_| {
            state = state.wrapping_mul(1664525).wrapping_add(1013904223);
            (state >> 24) as u8
        })
        .collect::<Vec<_>>();
    fs::write(src.join("blocks"), block.repeat(10))?;
    let f = tmp.path().join("test.zyl");
    let out = tmp.path().join("out");
    let pass = Some("тест".as_bytes());
    zyl_rs::pack(&src, &f, 5, pass)?;
    assert!(fs::metadata(&f)?.len() < 4 << 20);
    assert!(zyl_rs::unpack(&f, Some(&out), false, Some(b"wrong")).is_err());
    assert!(!out.exists());
    let mut bytes = vec![];
    zyl_rs::random::cat_with_password(&f, "blocks", Some((1048570, 130)), &mut bytes, pass)?;
    assert_eq!(bytes, block.repeat(2)[1048570..1048700]);
    zyl_rs::unpack(&f, Some(&out), false, pass)?;
    assert_eq!(fs::read(out.join("blocks"))?, block.repeat(10));
    Ok(())
}
#[test]
fn traversal() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let file = tmp.path().join("test.zip");
    let mut z = zip::ZipWriter::new(fs::File::create(&file)?);
    z.start_file("../escape", zip::write::SimpleFileOptions::default())?;
    z.finish()?;
    let out = tmp.path().join("result");
    assert!(zyl_rs::unpack(&file, Some(&out), false, None).is_err());
    assert!(!out.exists() && !tmp.path().join("escape").exists());
    Ok(())
}

#[test]
fn protected_series() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let base = tmp.path();
    let src = base.join("data");
    fixture(&src)?;
    let bytes = (0..37000).map(|i| (i % 241) as u8).collect::<Vec<_>>();
    fs::write(src.join("input"), &bytes)?;
    let archive = base.join("data.zyl");
    zyl_rs::volumes::pack(&src, &archive, 0, 2048, None)?;
    let first = base.join("data.zyl.001");
    zyl_rs::unpack(&first, None, false, None)?;
    let mut part = vec![];
    zyl_rs::random::cat(&first, "input", Some((2040, 8032)), &mut part)?;
    assert_eq!(part, &bytes[2040..10072]);
    zyl_rs::recovery::protect(&first, &base.join("data.zyl.rec"), 2, None)?;
    for n in [2, 5, 12] {
        fs::remove_file(base.join(format!("data.zyl.{n:03}")))?
    }
    let repaired = base.join("repaired.zyl");
    zyl_rs::recovery::repair(&archive, &repaired, None)?;
    let mut result = vec![];
    zyl_rs::random::cat(&repaired, "input", None, &mut result)?;
    assert_eq!(bytes, result);
    fs::remove_file(base.join("data.zyl.004"))?;
    assert!(zyl_rs::recovery::repair(&archive, &base.join("bad.zyl"), None).is_err());
    assert!(!base.join("bad.zyl").exists());
    Ok(())
}

#[test]
fn password_containers() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let src = tmp.path().join("data");
    fixture(&src)?;
    for ext in ["zip", "7z"] {
        let file = tmp.path().join(format!("protected.{ext}"));
        let out = tmp.path().join(ext);
        let pass = Some(b"password".as_slice());
        zyl_rs::pack(&src, &file, 1, pass)?;
        assert!(zyl_rs::unpack(&file, Some(&out), false, Some(b"wrong")).is_err());
        assert!(!out.exists());
        zyl_rs::unpack(&file, Some(&out), false, pass)?;
        assert!(out.join("empty").is_file());
    }
    Ok(())
}
