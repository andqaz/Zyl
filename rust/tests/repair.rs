//! Сценарии восстановления ZIP без каталога, с обрывом записи и повреждёнными CRC.
use std::{
    fs,
    io::{Read, Write},
    process::Command,
};
use zip::{ZipArchive, ZipWriter, write::SimpleFileOptions};
#[test]
fn damaged_central_and_body() {
    let root = tempfile::tempdir().unwrap();
    let bad = root.path().join("lost.zip");
    let target = root.path().join("safe.zip");
    let mut writer = ZipWriter::new(std::io::Cursor::new(Vec::new()));
    let stored = SimpleFileOptions::default().compression_method(zip::CompressionMethod::Stored);
    writer.start_file("bad.txt", stored).unwrap();
    writer.write_all(b"damaged").unwrap();
    writer
        .start_file(
            "folder/важно.txt",
            SimpleFileOptions::default().large_file(true),
        )
        .unwrap();
    writer.write_all(&[45; 120000]).unwrap();
    writer.start_file("../outside", stored).unwrap();
    writer.write_all(b"not allowed").unwrap();
    writer.start_file("empty", stored).unwrap();
    let mut raw = writer.finish().unwrap().into_inner();
    raw[37] ^= 1;
    raw.truncate(memchr::memmem::find(&raw, b"PK\x01\x02").unwrap());
    fs::write(&bad, &raw).unwrap();
    let result = Command::new(env!("CARGO_BIN_EXE_zyl-rs"))
        .args(["repair", "-progress"])
        .arg(&bad)
        .arg(&target)
        .output()
        .unwrap();
    assert!(result.status.success(), "{:?}", result.stderr);
    assert!(
        String::from_utf8(result.stdout)
            .unwrap()
            .contains("RECOVERED 2 SKIPPED 2")
    );
    assert_eq!(fs::read(&bad).unwrap(), raw);
    let mut zip = ZipArchive::new(fs::File::open(&target).unwrap()).unwrap();
    assert_eq!(zip.len(), 2);
    let mut data = vec![];
    zip.by_name("folder/важно.txt")
        .unwrap()
        .read_to_end(&mut data)
        .unwrap();
    assert_eq!(data, vec![45; 120000]);
    assert_eq!(zip.by_name("empty").unwrap().size(), 0);
    assert!(zyl_rs::zip_repair::recover(&bad, &target).is_err());
}

#[test]
fn streaming_descriptors() {
    use byteorder::{LittleEndian as Le, WriteBytesExt};
    let root = tempfile::tempdir().unwrap();
    let input = root.path().join("input.zip");
    let data = b"before PK\x07\x08 and after";
    for method in [0, 8] {
        let payload = if method == 0 {
            data.to_vec()
        } else {
            let mut enc = flate2::write::DeflateEncoder::new(Vec::new(), Default::default());
            enc.write_all(data).unwrap();
            enc.finish().unwrap()
        };
        let mut raw = b"PK\x03\x04\x14\x00\x08\x00".to_vec();
        raw.write_u16::<Le>(method).unwrap();
        raw.extend([0; 16]);
        raw.extend(b"\x01\x00\x00\x00a");
        raw.extend(&payload);
        if method == 0 {
            raw.extend(b"PK\x07\x08");
        }
        raw.write_u32::<Le>(zyl_codecs::crc32::hash(data)).unwrap();
        raw.write_u32::<Le>(payload.len() as u32).unwrap();
        raw.write_u32::<Le>(data.len() as u32).unwrap();
        fs::write(&input, &raw).unwrap();
        let output = root.path().join(format!("{method}.zip"));
        assert_eq!(
            zyl_rs::zip_repair::recover(&input, &output).unwrap(),
            (1, 0)
        );
        raw.pop();
        fs::write(&input, &raw).unwrap();
        let dest = root.path().join("partial.zip");
        assert!(zyl_rs::zip_repair::recover(&input, &dest).is_err());
        assert!(!dest.exists());
    }
}
