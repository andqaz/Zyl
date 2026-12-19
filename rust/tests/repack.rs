//! Сквозные проверки конвертера без полного извлечения промежуточного дерева.
use anyhow::Result;
use std::fs;
#[test]
fn streamed_containers() -> Result<()> {
    let root = tempfile::tempdir()?;
    let p = root.path();
    let src = p.join("source");
    fs::create_dir_all(src.join("empty"))?;
    fs::write(src.join("zero"), [])?;
    fs::write(src.join("текст.txt"), b"text")?;
    fs::write(src.join("binary"), vec![42; 1 << 20])?;
    for from in ["zip", "tar.gz", "tar.xz", "7z"] {
        let a = p.join(format!("a.{from}"));
        zyl_rs::pack(&src, &a, 1, None)?;
        for to in ["zip", "7z"] {
            let b = p.join(format!("b-{from}.{to}"));
            zyl_rs::jobs::convert(&a, &b, 1, None, true)?;
            let out = p.join(format!("result-{from}-{to}"));
            zyl_rs::unpack(&b, Some(&out), false, None)?;
            assert!(out.join("empty").is_dir());
            for name in ["zero", "текст.txt", "binary"] {
                assert!(fs::read(src.join(name))? == fs::read(out.join(name))?);
            }
        }
    }
    Ok(())
}
#[test]
fn truncated_stream() -> Result<()> {
    let root = tempfile::tempdir()?;
    let p = root.path();
    fs::write(p.join("sample"), [1; 9000])?;
    let src = p.join("in.tar.gz");
    let dst = p.join("out.zip");
    zyl_rs::pack(&p.join("sample"), &src, 1, None)?;
    let f = fs::File::options().write(true).open(&src)?;
    f.set_len(f.metadata()?.len() - 5)?;
    drop(f);
    assert!(zyl_rs::jobs::convert(&src, &dst, 1, None, true).is_err());
    assert!(!dst.exists());
    Ok(())
}
