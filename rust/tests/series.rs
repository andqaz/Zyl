//! Проверяет разбивку ZIP и 7z на части, чтение через границы и отказ при утрате тома.
use std::fs;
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
