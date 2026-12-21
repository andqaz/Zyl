//! Проверяет CLI с принудительным SDK и декодером Zyl в разных процессах.
//! Границы блоков и хвосты проверяются без изменения окружения тестового процесса.
#![cfg(feature = "alternate-codecs")]

use std::{fs, path::Path, process::Command};

fn run(mode: &str, action: &str, input: &Path, output: &Path, valid: bool) {
    let result = Command::new(env!("CARGO_BIN_EXE_zyl-rs"))
        .env("ZYL_CODECS", mode)
        .arg(action)
        .arg(input)
        .arg(output)
        .output()
        .unwrap();
    assert_eq!(
        result.status.code(),
        Some(if valid { 0 } else { 1 }),
        "{action} {input:?} {}",
        String::from_utf8_lossy(&result.stderr)
    );
    assert_eq!(output.exists(), valid);
}

#[test]
fn sdk_block_boundary_and_trailing_bytes() {
    let dir = tempfile::tempdir().unwrap();
    let input = dir.path().join("input.bin");
    let output = dir.path().join("restored");
    for size in [4 << 20, (4 << 20) + 1] {
        let data = vec![0x35; size];
        fs::write(&input, &data).unwrap();
        for ext in ["lzma", "lzma2", "xz"] {
            let file = input.with_extension(ext);
            run("sdk", "compress", &input, &file, true);
            for mode in ["own", "sdk"] {
                run(mode, "decompress", &file, &output, true);
                assert_eq!(fs::read(&output).unwrap().as_slice(), data.as_slice());
                fs::remove_file(&output).unwrap();
            }
            let mut packed = fs::read(&file).unwrap();
            packed.push(0x7e);
            fs::write(&file, packed).unwrap();
            run("sdk", "decompress", &file, &output, false);
            fs::remove_file(file).unwrap();
        }
    }
}

#[test]
fn seven_leading_directories_and_empty_archive() {
    let dir = tempfile::tempdir().unwrap();
    let src = dir.path().join("files");
    fs::create_dir(&src).unwrap();
    for count in [0, 1, 64, 65] {
        for n in 0..count {
            fs::create_dir_all(src.join(format!("a{n}"))).unwrap();
        }
        if count >= 64 {
            fs::write(src.join("z"), b"last").unwrap();
        }
        let archive = dir.path().join(format!("sample-{count}.7z"));
        let out = dir.path().join(format!("out-{count}"));
        run("sdk", "pack", &src, &archive, true);
        run("auto", "extract", &archive, &out, true);
        for n in 0..count {
            assert!(out.join(format!("a{n}")).is_dir());
        }
        assert_eq!(
            fs::read_dir(&out).unwrap().count(),
            count + usize::from(count >= 64)
        );
        if count >= 64 {
            assert_eq!(fs::read(out.join("z")).unwrap(), b"last");
        }
    }
}
