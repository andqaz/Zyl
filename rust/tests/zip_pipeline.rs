//! Проверяет границы параллельной записи ZIP и переход к потоковой обработке.
//! При любой ошибке временное дерево не должно оказаться в месте назначения.
use anyhow::Result;
use std::{fs, io::Read};

#[test]
fn mixed_entries_keep_order_and_bytes() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let dir = tmp.path().join("source");
    fs::create_dir_all(dir.join("空/Бос"))?;
    for i in 0..520 {
        fs::write(dir.join(format!("{i:04}.dat")), format!("Қазақша {i}"))?;
    }
    fs::write(dir.join("0520.bin"), vec![7; 512 << 10])?;
    fs::write(
        dir.join("0521.bin"),
        vec![9; zip::write::Prepared::MAX_BYTES + 1],
    )?;
    fs::write(dir.join("0522.txt"), [])?;
    fs::write(dir.join("0523.txt"), vec![2; (2 << 20) + 73])?;
    for level in [0, 5] {
        let file = tmp.path().join(format!("level-{level}.zip"));
        let out = tmp.path().join(format!("out-{level}"));
        zyl_rs::pack(&dir, &file, level, None)?;
        let archive = zip::ZipArchive::new(fs::File::open(&file)?)?;
        let names: Vec<_> = archive.raw_names().collect();
        assert!(names.is_sorted());
        assert_eq!(names.len(), 526);
        zyl_rs::unpack(&file, Some(&out), false, None)?;
        assert!(out.join("空/Бос").is_dir());
        for item in fs::read_dir(&dir)? {
            let item = item?;
            if item.file_type()?.is_file() {
                assert_eq!(
                    fs::read(out.join(item.file_name()))?,
                    fs::read(item.path())?
                );
            }
        }
    }
    Ok(())
}

#[test]
fn buffered_reader_rechecks_local_headers_after_seeks() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let src = tmp.path().join("src");
    fs::create_dir(&src)?;
    for i in 0..8 {
        fs::write(src.join(i.to_string()), vec![i; 48 << 10])?;
    }
    let file = tmp.path().join("random.zip");
    zyl_rs::pack(&src, &file, 0, None)?;
    let mut archive = zip::ZipArchive::new(fs::File::open(&file)?)?;
    for i in [7, 2, 3, 1, 5, 0, 0] {
        let mut data = Vec::new();
        archive.by_index(i)?.read_to_end(&mut data)?;
        assert_eq!(data, vec![i as u8; 48 << 10]);
    }
    let mut bytes = fs::read(file)?;
    // Локальное имя изменено, центральный каталог сохранился.
    bytes[30] ^= 1;
    let mut archive = zip::ZipArchive::new(std::io::Cursor::new(bytes))?;
    assert!(archive.by_index(0).is_err());
    Ok(())
}

#[test]
fn bounded_input_preserves_store_and_deflate() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let src = tmp.path().join("bytes");
    let mut seed = 7u32;
    let mut data: Vec<u8> = (0..300001)
        .map(|_| {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            seed as u8
        })
        .collect();
    for method in [0, 8] {
        if method == 8 {
            data.fill(3);
        }
        fs::write(&src, &data)?;
        let mut input = fs::File::open(&src)?;
        let opts = zip::write::SimpleFileOptions::default()
            .compression_method(zip::CompressionMethod::Deflated)
            .compression_level(Some(5));
        let prepared = zip::write::Prepared::bounded_file("file", opts, &mut input, data.len())?;
        let mut writer = zip::ZipWriter::new(std::io::Cursor::new(Vec::new()));
        writer.append_prepared(vec![prepared])?;
        let encoded = writer.finish()?.into_inner();
        assert_eq!(encoded[8], method);
        let mut reader = zip::ZipArchive::new(std::io::Cursor::new(encoded))?;
        let mut decoded = Vec::new();
        reader.by_index(0)?.read_to_end(&mut decoded)?;
        assert!(decoded == data);
    }
    Ok(())
}

#[test]
fn independent_decoder_rejects_a_wrong_crc() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let dir = tmp.path().join("input");
    fs::create_dir(&dir)?;
    for i in 0..6 {
        fs::write(dir.join(format!("file{i}")), vec![i; 300_000])?;
    }
    let file = tmp.path().join("large.zip");
    zyl_rs::pack(&dir, &file, 5, None)?;
    let mut raw = fs::read(&file)?;
    let archive = zip::ZipArchive::new(std::io::Cursor::new(&raw))?;
    assert!(archive.deflate_info(5).is_some());
    let central = raw.windows(4).rposition(|b| b == b"PK\x01\x02").unwrap();
    raw[central + 16] ^= 1;
    fs::write(&file, raw)?;
    let dest = tmp.path().join("output");
    assert!(zyl_rs::unpack(&file, Some(&dest), false, None).is_err());
    assert!(!dest.exists());
    Ok(())
}

#[test]
fn late_crc_failure_discards_pending_writes() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let src = tmp.path().join("src");
    fs::create_dir(&src)?;
    for i in 0..96 {
        fs::write(src.join(format!("{i:02}")), [i; 32])?;
    }
    let file = tmp.path().join("damaged.zip");
    zyl_rs::pack(&src, &file, 0, None)?;
    let mut bytes = fs::read(&file)?;
    let mut archive = zip::ZipArchive::new(std::io::Cursor::new(&bytes))?;
    let offset = archive.by_index(95)?.data_start() as usize;
    bytes[offset] ^= 1;
    fs::write(&file, bytes)?;
    let out = tmp.path().join("out");
    assert!(zyl_rs::unpack(&file, Some(&out), false, None).is_err());
    assert!(!out.exists());
    Ok(())
}

#[test]
fn parallel_store_checks_bounds_and_rolls_back_corruption() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let src = tmp.path().join("src");
    fs::create_dir(&src)?;
    let sizes = [
        4095,
        4096,
        128 << 10,
        (128 << 10) + 1,
        1 << 20,
        (1 << 20) + 1,
    ];
    for (i, size) in sizes.iter().enumerate() {
        fs::write(src.join(i.to_string()), vec![i as u8; *size])?;
    }
    let file = tmp.path().join("store.zip");
    zyl_rs::pack(&src, &file, 0, None)?;
    let mut bytes = fs::read(&file)?;
    let mut archive = zip::ZipArchive::new(std::io::Cursor::new(&bytes))?;
    for i in 0..sizes.len() {
        assert!(archive.deflate_info(i).is_none());
        let parallel = if cfg!(windows) {
            matches!(i, 3 | 4)
        } else {
            matches!(i, 1..=4)
        };
        assert_eq!(archive.parallel_info(i).is_some(), parallel);
    }
    let offset = archive.by_index(3)?.data_start() as usize;
    bytes[offset] ^= 1;
    fs::write(&file, bytes)?;
    let dest = tmp.path().join("out");
    assert!(zyl_rs::unpack(&file, Some(&dest), false, None).is_err());
    assert!(!dest.exists());
    Ok(())
}

#[cfg(windows)]
#[test]
fn single_zip_commits_only_checked_data() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let src = tmp.path().join("данные.txt");
    for (n, size) in [0, 13, 128 << 10, (128 << 10) + 1].into_iter().enumerate() {
        let data = vec![42; size];
        fs::write(&src, &data)?;
        let file = tmp.path().join(format!("{n}.zip"));
        zyl_rs::pack(&src, &file, 0, None)?;
        let dest = tmp.path().join(format!("out-{n}"));
        zyl_rs::unpack(&file, Some(&dest), false, None)?;
        assert_eq!(fs::read(dest.join("данные.txt"))?, data);
        assert!(zyl_rs::unpack(&file, Some(&dest), false, None).is_err());
        if size > 0 {
            let mut bytes = fs::read(&file)?;
            let offset = zip::ZipArchive::new(std::io::Cursor::new(&bytes))?
                .by_index(0)?
                .data_start() as usize;
            bytes[offset] ^= 1;
            fs::write(&file, bytes)?;
            let bad = tmp.path().join("bad");
            assert!(zyl_rs::unpack(&file, Some(&bad), false, None).is_err());
            assert!(!bad.exists());
        }
    }
    Ok(())
}

/// Группировка не должна терять остаток очереди при смене метода или на конце ZIP.
#[cfg(any(windows, target_os = "linux"))]
#[test]
fn interleaved_directory_batches_preserve_every_file() -> Result<()> {
    use std::io::Write;
    use zip::{CompressionMethod, ZipWriter, write::SimpleFileOptions};

    let tmp = tempfile::tempdir()?;
    let archive = tmp.path().join("folders.zip");
    let out = tmp.path().join("result");
    let mut zip = ZipWriter::new(fs::File::create(&archive)?);
    let mut expected = Vec::new();
    for i in 0..1609 {
        let name = format!("Каталог-{}/日本語-{i}.txt", i % 40);
        let method = if i == 689 {
            CompressionMethod::Stored
        } else {
            CompressionMethod::Deflated
        };
        let bytes = match i {
            590 => vec![1; 150_000],
            n if n % 5 == 0 => Vec::new(),
            _ => i.to_string().into_bytes(),
        };
        zip.start_file(
            &name,
            SimpleFileOptions::default().compression_method(method),
        )?;
        zip.write_all(&bytes)?;
        expected.push((name, bytes));
    }
    drop(zip.finish()?);
    zyl_rs::unpack(&archive, Some(&out), false, None)?;
    for (name, bytes) in expected {
        assert_eq!(fs::read(out.join(&name))?, bytes, "{name}");
    }
    Ok(())
}

#[test]
fn mixed_writer_queues_discard_tree_on_late_store_failure() -> Result<()> {
    use std::io::{Cursor, Write};
    use zip::{CompressionMethod, ZipArchive, ZipWriter, write::SimpleFileOptions};

    let tmp = tempfile::tempdir()?;
    let file = tmp.path().join("mixed.zip");
    let dest = tmp.path().join("out");
    let mut writer = ZipWriter::new(Cursor::new(Vec::new()));
    for i in 0..160 {
        let method = if i % 2 == 0 {
            CompressionMethod::Deflated
        } else {
            CompressionMethod::Stored
        };
        writer.start_file(
            format!("каталог-{}/{i}.bin", i / 20),
            SimpleFileOptions::default().compression_method(method),
        )?;
        writer.write_all(&[i as u8; 8192])?;
    }
    let mut data = writer.finish()?.into_inner();
    let start = ZipArchive::new(Cursor::new(&data))?
        .by_index(159)?
        .data_start();
    data[start as usize] ^= 1;
    fs::write(&file, &data)?;
    assert!(zyl_rs::unpack(&file, Some(&dest), false, None).is_err());
    assert!(!dest.exists());
    data[start as usize] ^= 1;
    fs::write(&file, &data)?;
    zyl_rs::unpack(&file, Some(&dest), false, None)?;
    for i in 0..160 {
        let path = dest.join(format!("каталог-{}/{i}.bin", i / 20));
        assert_eq!(fs::read(path)?, vec![i as u8; 8192]);
    }
    Ok(())
}

#[cfg(windows)]
#[test]
fn shared_directory_handles_keep_identical_names_separate() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let src = tmp.path().join("source");
    let out = tmp.path().join("out");
    let archive = tmp.path().join("siblings.zip");
    // Каждая папка занимает несколько групп. Имена совпадают, содержимое различается.
    for folder in ["один", "два", "三"] {
        fs::create_dir_all(src.join(folder))?;
        for i in 0..150 {
            fs::write(
                src.join(folder).join(format!("{i}.txt")),
                format!("{folder}-{i}").repeat(128),
            )?;
        }
    }
    zyl_rs::pack(&src, &archive, 5, None)?;
    zyl_rs::unpack(&archive, Some(&out), false, None)?;
    for folder in ["один", "два", "三"] {
        for i in 0..150 {
            let path = std::path::Path::new(folder).join(format!("{i}.txt"));
            assert_eq!(fs::read(src.join(&path))?, fs::read(out.join(&path))?);
        }
    }
    Ok(())
}
