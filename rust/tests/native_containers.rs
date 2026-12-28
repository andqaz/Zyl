//! Проверяет границы формата ZIP64, целостность данных и безопасный отказ
//! при повреждениях каталога 7z. Тесты не требуют внешнего архиватора.
use anyhow::Result;
use std::io::{Cursor, Read, Write};
use zip::{AesMode, CompressionMethod, ZipArchive, ZipWriter, write::SimpleFileOptions};

#[test]
fn zip64_directory_crosses_legacy_count() -> Result<()> {
    let mut writer = ZipWriter::new(Cursor::new(Vec::new()));
    let stored = SimpleFileOptions::default().compression_method(CompressionMethod::Stored);
    for index in 0..=u16::MAX {
        writer.start_file(format!("文書/{index}"), stored)?;
    }
    writer.write_all(b"last")?;
    let mut archive = ZipArchive::new(writer.finish()?)?;
    assert_eq!(archive.len(), 65536);
    let mut bytes = Vec::new();
    archive.by_index(65535)?.read_to_end(&mut bytes)?;
    assert_eq!(bytes, b"last");
    Ok(())
}

#[test]
fn zip_checks_exact_length_reads_and_empty_aes() -> Result<()> {
    for encrypted in [false, true] {
        let mut writer = ZipWriter::new(Cursor::new(Vec::new()));
        let mut options =
            SimpleFileOptions::default().compression_method(CompressionMethod::Stored);
        if encrypted {
            options = options.with_aes_encryption(AesMode::Aes256, "pass");
        }
        writer.start_file("first", options)?;
        if !encrypted {
            writer.write_all(b"data")?;
        }
        let mut bytes = writer.finish()?.into_inner();
        let mut valid = ZipArchive::new(Cursor::new(&bytes))?;
        let raw = valid.by_index_raw(0)?;
        let end = (raw.data_start() + raw.compressed_size()) as usize;
        drop(raw);
        drop(valid);
        bytes[end - 1] ^= 1;
        let mut damaged = ZipArchive::new(Cursor::new(bytes))?;
        if encrypted {
            assert!(
                damaged
                    .by_index_decrypt(0, b"pass")
                    .and_then(|mut e| Ok(e.read(&mut [0])?))
                    .is_err()
            );
        } else {
            assert!(damaged.by_index(0)?.read_exact(&mut [0; 4]).is_err());
        }
    }
    Ok(())
}

#[test]
fn seven_rejects_invalid_start_and_truncated_catalog() -> Result<()> {
    use seven::{ArchiveEntry, ArchiveReader, ArchiveWriter, Password};
    let mut writer = ArchiveWriter::new(Cursor::new(Vec::new()), 1, None)?;
    writer.push_archive_entry(ArchiveEntry::new_file("файл"), Some(&b"check"[..]))?;
    let bytes = writer.finish()?.into_inner();
    for end in 0..bytes.len() {
        assert!(ArchiveReader::new(Cursor::new(&bytes[..end]), Password::empty()).is_err());
    }
    for index in [0, 8, 12, 20, 28, bytes.len() - 1] {
        let mut copy = bytes.clone();
        copy[index] ^= 1;
        assert!(ArchiveReader::new(Cursor::new(copy), Password::empty()).is_err());
    }
    Ok(())
}

#[test]
fn repeated_deflate_outputs_are_independent() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let file = tmp.path().join("copies.zip");
    let mut zip = ZipWriter::new(std::fs::File::create(&file)?);
    let opts = SimpleFileOptions::default().compression_method(CompressionMethod::Deflated);
    let data = b"long repeated line".repeat(1024);
    for name in ["first", "second", "third"] {
        zip.start_file(name, opts)?;
        zip.write_all(&data)?;
    }
    drop(zip.finish()?);
    let out = tmp.path().join("out");
    zyl_rs::unpack(&file, Some(&out), false, None)?;
    std::fs::write(out.join("first"), b"edited")?;
    assert_eq!(std::fs::read(out.join("second"))?, data);
    assert_eq!(std::fs::read(out.join("third"))?, data);
    let mut bytes = std::fs::read(&file)?;
    let offset = ZipArchive::new(Cursor::new(&bytes))?
        .by_index(1)?
        .data_start() as usize;
    // Меняем именно вторую запись с тем же CRC в каталоге.
    bytes[offset] |= 6;
    std::fs::write(&file, bytes)?;
    let bad = tmp.path().join("bad");
    assert!(zyl_rs::unpack(&file, Some(&bad), false, None).is_err());
    assert!(!bad.exists());
    Ok(())
}

#[test]
fn independent_seven_preserves_order_and_boundaries() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let src = tmp.path().join("src");
    std::fs::create_dir(&src)?;
    for i in 0..141 {
        let len = match i {
            66 => 0,
            67 => 65536,
            68 => 65535,
            _ => 200 + i,
        };
        std::fs::write(src.join(format!("тест-{i:03}")), vec![i as u8; len])?;
    }
    let file = tmp.path().join("files.7z");
    zyl_rs::pack_seven_profile(
        &src,
        &file,
        5,
        None,
        zyl_rs::SevenProfile {
            solid: false,
            ppmd: false,
        },
        None,
    )?;
    let archive = seven::ArchiveReader::new(std::fs::File::open(&file)?, seven::Password::empty())?;
    let entries = &archive.archive().files;
    assert_eq!(entries.len(), 141);
    assert!(entries.iter().map(|e| e.name()).is_sorted());
    let out = tmp.path().join("out");
    zyl_rs::unpack(&file, Some(&out), false, None)?;
    for e in entries {
        assert_eq!(
            std::fs::read(src.join(e.name()))?,
            std::fs::read(out.join(e.name()))?
        );
    }
    Ok(())
}
