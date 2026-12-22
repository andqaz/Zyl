//! Проверка группировки, содержимого кандидатов и фактических пробных архивов WinUI.
use anyhow::Result;
use std::fs;
use zyl_rs::archive_map::analyze;
#[test]
fn analyze_content() -> Result<()> {
    let temp = tempfile::tempdir()?;
    let source = temp.path().join("source");
    fs::create_dir_all(source.join("docs"))?;
    fs::write(source.join("docs/1.txt"), b"abcdef")?;
    fs::write(source.join("docs/2.txt"), b"abcdeg")?;
    fs::write(source.join("3.csv"), b"abcdef")?;
    for ext in ["zip", "zyl", "7z"] {
        let a = temp.path().join(format!("a.{ext}"));
        zyl_rs::pack(&source, &a, 1, None)?;
        let r = analyze(&a, "inspect", "")?;
        assert_eq!(r["Count"], 3);
        assert_eq!(r["Size"], 18);
        assert_eq!(r["Groups"].as_array().unwrap().len(), 2);
        let r = analyze(&a, "folders", "docs/")?;
        assert_eq!(r["Count"], 2);
        let r = analyze(&a, "duplicates", "")?;
        assert_eq!(r["Extra"], 1);
        assert_eq!(
            r["Groups"][0]["Paths"],
            serde_json::json!(["3.csv", "docs/1.txt"])
        );
        assert_eq!(r["Size"], 6);
        if ext == "zip" {
            let r = analyze(&a, "compare", "")?;
            assert_eq!(r["Trials"].as_array().unwrap().len(), 3);
        }
    }
    Ok(())
}
