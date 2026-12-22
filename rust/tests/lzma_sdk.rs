//! Проверяет CLI с принудительным SDK и декодером Zyl в разных процессах.
//! Границы блоков и хвосты проверяются без изменения окружения тестового процесса.
#![cfg(feature = "alternate-codecs")]

use std::{fs, path::Path, process::Command};

#[test]
fn related_sections_advertise_the_distance_they_use() {
    use std::io::{Read, Write};
    use zyl_codecs::{LzWriter, Lzma2Reader};
    const WINDOW: usize = 4 << 20;
    let mut x = 42u32;
    let mut data: Vec<u8> = (0..WINDOW)
        .map(|_| {
            x = x.wrapping_mul(1664525).wrapping_add(1013904223);
            (x >> 24) as u8
        })
        .collect();
    data.extend_from_within(..);
    for i in (WINDOW + 70..data.len()).step_by(65536) {
        data[i] ^= 1;
    }
    let mut writer = LzWriter::solid(Vec::new(), 5, WINDOW as u32);
    writer.write_all(&data).unwrap();
    let (packed, dict) = writer.finish_with_window(1 << 20).unwrap();
    assert_eq!(dict, WINDOW as u32);
    assert!(packed.len() < WINDOW + 65536);
    let mut decoded = Vec::new();
    Lzma2Reader::buffered(packed.as_slice(), dict)
        .unwrap()
        .read_to_end(&mut decoded)
        .unwrap();
    assert!(decoded == data);
}

#[test]
fn solid_sections_keep_order_across_pair_boundary() {
    use std::io::{Read, Write};
    use zyl_codecs::{LzWriter, Lzma2Reader};

    const SECTION: usize = 4 << 20;
    const DICT: u32 = 1 << 20;
    let mut data = vec![0x35; SECTION];
    data.resize(2 * SECTION, 0x87);
    data.push(0x14);
    for size in [SECTION + 1, 2 * SECTION, data.len()] {
        let mut writer = LzWriter::solid(Vec::new(), 5, DICT);
        for part in data[..size].chunks(65537) {
            writer.write_all(part).unwrap();
        }
        let packed = writer.finish().unwrap();
        {
            let parallel = Lzma2Reader::independent_sections(&packed, DICT, size)
                .unwrap()
                .expect("independent SDK sections");
            assert!(parallel == data[..size]);
            for truncated in [0, 1, 4, packed.len() - 1] {
                assert!(
                    Lzma2Reader::independent_sections(&packed[..truncated], DICT, size)
                        .unwrap()
                        .is_none()
                );
            }
            assert!(
                Lzma2Reader::independent_sections(&packed, DICT, size - 1)
                    .unwrap()
                    .is_none()
            );
        }
        let mut decoder =
            Lzma2Reader::buffered_sized(packed.as_slice(), DICT, size as u64).unwrap();
        let mut restored = Vec::new();
        decoder.read_to_end(&mut restored).unwrap();
        assert_eq!(restored.len(), size);
        assert!(restored == data[..size]);
    }
}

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
