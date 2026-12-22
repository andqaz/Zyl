//! Проверяет разбивку ZIP и 7z на части, чтение через границы и отказ при утрате тома.
use std::fs;

/// Проверяет диагностику до открытия кодека и запроса пароля.
#[test]
fn missing_middle_volume() -> anyhow::Result<()> {
    let dir = tempfile::tempdir()?;
    for ext in ["zip", "7z", "zyl"] {
        let first = dir.path().join(format!("test.{ext}.001"));
        fs::write(&first, [0; 512])?;
        fs::write(first.with_extension("003"), [0; 256])?;
        let out = dir.path().join("output");
        let error = zyl_rs::unpack(&first, Some(&out), false, Some(b"test")).unwrap_err();
        assert!(error.to_string().contains("missing volume .002"), "{error}");
        assert!(!out.exists());
    }
    Ok(())
}

#[test]
fn series() -> anyhow::Result<()> {
    for ext in ["zip", "7z"] {
        let dir = tempfile::tempdir()?;
        let p = dir.path();
        let src = p.join("input");
        let data: Vec<_> = (0u32..50000)
            .flat_map(|n| n.wrapping_mul(2654435761).to_le_bytes())
            .collect();
        fs::write(&src, &data)?;
        let base = p.join(format!("a.{ext}"));
        let first = p.join(format!("a.{ext}.001"));
        let second = p.join(format!("a.{ext}.002"));
        zyl_rs::volumes::pack(&src, &base, 3, 8192, None)?;
        assert!(second.exists());
        let out = p.join("out");
        zyl_rs::unpack(&first, Some(&out), false, None)?;
        assert!(fs::read(out.join("input"))? == data);
        let mut preview = vec![];
        zyl_rs::viewer::read(&first, "input", None, &mut preview)?;
        assert!(preview == data);
        fs::remove_file(second)?;
        let broken = p.join("broken");
        assert!(zyl_rs::unpack(&first, Some(&broken), false, None).is_err());
        assert!(!broken.exists());
    }
    Ok(())
}
