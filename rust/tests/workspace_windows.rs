//! Проверка помощника CLI при задержке закрытия файлов в Windows.
//! Имитирует временную блокировку после завершения основного процесса.
#![cfg(windows)]

use std::fs::OpenOptions;
use std::io::{BufRead, BufReader};
use std::os::windows::fs::OpenOptionsExt;
use std::process::{Command, Stdio};
use std::time::Duration;

#[test]
fn cleanup_survives_temporary_sharing_violation() {
    let parent = tempfile::tempdir().unwrap();
    let mut owner = Command::new(env!("CARGO_BIN_EXE_zyl-rs"))
        .arg("--own-temporary-directory")
        .arg(parent.path())
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()
        .unwrap();
    let mut name = String::new();
    BufReader::new(owner.stdout.take().unwrap())
        .read_line(&mut name)
        .unwrap();
    assert!(name.trim_end().starts_with(".zyl-work-"));
    let work = parent.path().join(name.trim_end());
    let lock = OpenOptions::new()
        .create_new(true)
        .write(true)
        .share_mode(0)
        .open(work.join("busy"))
        .unwrap();
    drop(owner.stdin.take());
    std::thread::sleep(Duration::from_millis(120));
    drop(lock);
    assert!(owner.wait().unwrap().success());
    assert!(!work.try_exists().unwrap());
}
