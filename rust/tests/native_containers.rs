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
