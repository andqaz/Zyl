//! Проверяет логические нули, частичное чтение и физические пропуски в ZYL.
use std::{
    fs::File,
    io::{Read, Seek, SeekFrom, Write},
    process::Command,
};
#[test]
fn sparse_roundtrip() {
    let temp = tempfile::tempdir().unwrap();
    let dir = temp.path();
    let src = dir.join("src");
    std::fs::create_dir(&src).unwrap();
    let path = src.join("data");
    let mut file = File::create_new(&path).unwrap();
    #[cfg(windows)]
    assert!(
        Command::new("fsutil.exe")
            .args(["sparse", "setflag"])
            .arg(&path)
            .status()
            .unwrap()
            .success()
    );
    file.seek(SeekFrom::Start(32 << 20)).unwrap();
    file.write_all(b"zyl").unwrap();
    file.set_len(64 << 20).unwrap();
    drop(file);
    let archive = dir.join("archive.zyl");
    let cli = env!("CARGO_BIN_EXE_zyl-rs");
    assert!(
        Command::new(cli)
            .args(["create", "--level", "0", "--verify"])
            .arg(&src)
            .arg(&archive)
            .status()
            .unwrap()
            .success()
    );
    assert!(archive.metadata().unwrap().len() < 1024 * 1024);
    let data = Command::new(cli)
        .arg("cat")
        .arg(&archive)
        .args(["data", "33554430", "7"])
        .output()
        .unwrap();
    assert!(data.status.success());
    assert_eq!(data.stdout, b"\0\0zyl\0\0");
    let output = dir.join("out");
    assert!(
        Command::new(cli)
            .arg("extract")
            .arg(&archive)
            .arg(&output)
            .status()
            .unwrap()
            .success()
    );
    let restored = output.join("data");
    assert_eq!(restored.metadata().unwrap().len(), 64 << 20);
    let mut f = File::open(restored).unwrap();
    let mut expected = vec![0; 64 << 20];
    expected[33554432..33554435].copy_from_slice(b"zyl");
    let mut actual = vec![];
    f.read_to_end(&mut actual).unwrap();
    assert!(actual == expected);
}
