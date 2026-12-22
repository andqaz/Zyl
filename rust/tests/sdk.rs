//! Проверка SDK без запуска CLI. Проверяет потоковый API, отказ получателя,
//! перенос метаданных и выполнение операций вне потока вызывающего кода.
use anyhow::Result;
use std::{
    fs,
    sync::Arc,
    task::{Context, Poll, Wake, Waker},
    thread,
};
use zyl_rs::sdk::{Archive, Change, Options};

struct Signal(thread::Thread);
impl Wake for Signal {
    fn wake(self: Arc<Self>) {
        self.0.unpark()
    }
}
fn wait<T>(future: impl Future<Output = T>) -> T {
    let waker = Waker::from(Arc::new(Signal(thread::current())));
    let mut task = std::pin::pin!(future);
    loop {
        match task.as_mut().poll(&mut Context::from_waker(&waker)) {
            Poll::Ready(value) => return value,
            Poll::Pending => thread::park(),
        }
    }
}

#[test]
fn native_api() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let root = tmp.path();
    let src = root.join("src");
    fs::create_dir(&src)?;
    fs::write(src.join("x"), b"0123456789")?;
    let a = Archive::open(root.join("one.zyl"));
    assert!(a.with_password("bad\n").is_err());
    a.create(&src, Options::default())?;
    let caller = thread::current().id();
    let entries = wait(a.run(move |job| {
        assert_ne!(caller, thread::current().id());
        job.verify()?;
        job.list()
    }))?;
    assert_eq!(entries[0].path, "x");
    assert_eq!(entries[0].size, 10);
    assert!(a.visit(|_| anyhow::bail!("stop")).is_err());
    let mut data = vec![];
    a.copy("x", &mut data)?;
    assert_eq!(data, b"0123456789");
    assert_eq!(a.read_range("x", 2, 4)?, b"2345");
    assert!(a.read_range("x", 0, (64 << 20) + 1).is_err());
    assert!(a.copy_range("x", u64::MAX, 1, &mut data).is_err());
    assert!(a.copy("x", &mut &mut [0u8; 2][..]).is_err());
    let out = root.join("out");
    a.extract(&out, &["x".into()])?;
    assert_eq!(fs::read(out.join("x"))?, data);
    let edited = root.join("two.zyl");
    a.edit(
        &edited,
        &[Change {
            op: "rename".into(),
            name: "x".into(),
            target: "y".into(),
        }],
    )?;
    assert_eq!(Archive::open(edited).read_range("y", 0, 10)?, data);
    let classic = root.join("classic.zyl");
    a.classic(&classic)?;
    Archive::open(classic).verify()?;
    a.protect(&root.join("one.zyl.rec"), 2)?;
    let fixed = root.join("fixed.zyl");
    a.repair(&fixed)?;
    Archive::open(fixed).verify()
}

#[test]
fn native_metadata() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let src = tmp.path().join("src");
    fs::create_dir(&src)?;
    let file = src.join("data");
    fs::write(&file, b"test")?;
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        fs::set_permissions(&file, fs::Permissions::from_mode(0o751))?;
    }
    #[cfg(windows)]
    {
        use std::os::windows::ffi::OsStrExt;
        use windows_sys::Win32::Storage::FileSystem::*;
        let path: Vec<_> = file.as_os_str().encode_wide().chain([0]).collect();
        // SAFETY: путь заканчивается нулём и принадлежит тестовому каталогу.
        assert_ne!(
            unsafe {
                SetFileAttributesW(
                    path.as_ptr(),
                    FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_NOT_CONTENT_INDEXED,
                )
            },
            0
        );
    }
    let path = tmp.path().join("metadata.zyl");
    let out = tmp.path().join("out");
    Archive::open(&path).create(&src, Options::default())?;
    zyl_rs::extract_metadata(&path, &out, None, true)?;
    let imported = tmp.path().join("imported.zyl");
    Archive::open(&path).edit(
        &imported,
        &[Change {
            op: "add".into(),
            name: "nested/copy".into(),
            target: file.to_str().unwrap().to_owned(),
        }],
    )?;
    let restored = tmp.path().join("edited");
    zyl_rs::extract_metadata(&imported, &restored, None, true)?;
    let copy = fs::metadata(restored.join("nested/copy"))?;
    let before = fs::metadata(file)?;
    let after = fs::metadata(out.join("data"))?;
    assert_eq!(before.modified()?, after.modified()?);
    assert_eq!(before.modified()?, copy.modified()?);
    #[cfg(unix)]
    {
        use std::os::unix::fs::MetadataExt;
        assert_eq!(before.mode(), copy.mode());
        assert_eq!(
            (before.uid(), before.gid(), before.mode()),
            (after.uid(), after.gid(), after.mode())
        );
    }
    #[cfg(windows)]
    {
        use std::os::windows::fs::MetadataExt;
        assert_eq!(before.file_attributes(), after.file_attributes());
        assert_eq!(before.file_attributes(), copy.file_attributes());
    }
    Ok(())
}
