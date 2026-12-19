//! Параллельные проверки очереди, границ блоков, транзакций и повреждений.
//! Каждый сценарий управляет только собственным временным деревом.
use anyhow::Result;
use std::{fs, io::Write, sync::Barrier};
use zyl_rs::{edit, pack, random::cat, unpack};
#[test]
fn concurrent_publication() -> Result<()> {
    let temp = tempfile::tempdir()?;
    let input = temp.path().join("tree");
    fs::create_dir(&input)?;
    for i in 0..128 {
        fs::write(input.join(i.to_string()), vec![i as u8; 8192 + i])?
    }
    let dest = temp.path().join("data.zyl");
    let barrier = Barrier::new(12);
    std::thread::scope(|s| {
        let workers: Vec<_> = (0..12)
            .map(|_| {
                s.spawn(|| {
                    barrier.wait();
                    pack(&input, &dest, 1, None)
                })
            })
            .collect();
        let mut winners = 0;
        for thread in workers {
            winners += thread.join().unwrap().is_ok() as usize
        }
        assert_eq!(winners, 1);
    });
    unpack(&dest, None, false, None)?;
    assert_eq!(fs::read_dir(temp.path())?.count(), 2);
    Ok(())
}
#[test]
fn indexed_and_sequential() -> Result<()> {
    let temp = tempfile::tempdir()?;
    let src = temp.path().join("tree");
    fs::create_dir(&src)?;
    let block = 1 << 20;
    for (i, n) in [0, 1, block - 1, block, block + 1, 8 * block + 13]
        .into_iter()
        .enumerate()
    {
        fs::write(
            src.join(i.to_string()),
            (0..n)
                .map(|j| (j * 31 + i) % 199)
                .map(|b| b as u8)
                .collect::<Vec<_>>(),
        )?
    }
    let f = temp.path().join("test.zyl");
    pack(&src, &f, 5, None)?;
    std::thread::scope(|s| {
        let workers: Vec<_> = (0..8)
            .map(|id| {
                s.spawn({
                    let f = &f;
                    move || -> Result<()> {
                        for i in 0..128 {
                            let pos = (i * 65536 + id * 8111) % (8 * block - 4096);
                            let mut data = vec![];
                            cat(f, "5", Some((pos as u64, 4096)), &mut data)?;
                            assert!(
                                data.iter()
                                    .enumerate()
                                    .all(|(j, &v)| v as usize == ((pos + j) * 31 + 5) % 199)
                            );
                        }
                        Ok(())
                    }
                })
            })
            .collect();
        for t in workers {
            t.join().unwrap()?
        }
        Ok::<_, anyhow::Error>(())
    })?;
    unpack(&f, None, false, None)?;
    let mut out = vec![];
    assert!(cat(&f, "4", Some((u64::MAX, 1)), &mut out).is_err());
    assert!(out.is_empty());
    Ok(())
}
#[test]
fn malformed_inputs() -> Result<()> {
    let temp = tempfile::tempdir()?;
    let src = temp.path().join("x");
    fs::write(&src, b"test")?;
    let f = temp.path().join("test.zyl");
    pack(&src, &f, 0, None)?;
    let good = fs::read(&f)?;
    let mut w = fs::OpenOptions::new().write(true).open(&f)?;
    use std::io::Seek;
    for n in (0..good.len()).rev() {
        w.set_len(n as u64)?;
        assert!(unpack(&f, None, false, None).is_err())
    }
    let mut seed = 96u32;
    for _ in 0..4096 {
        let mut b = good.clone();
        seed = seed.wrapping_mul(1664525).wrapping_add(1013904223);
        let i = seed as usize % (b.len() - 4);
        for (a, v) in b[i..].iter_mut().zip(seed.to_le_bytes()) {
            *a ^= v
        }
        w.rewind()?;
        w.write_all(&b)?;
        assert!(unpack(&f, None, false, None).is_err());
    }
    Ok(())
}
#[test]
fn revision() -> Result<()> {
    let temp = tempfile::tempdir()?;
    let src = temp.path().join("dir");
    fs::create_dir_all(src.join("sub"))?;
    fs::write(src.join("sub/a"), b"ok")?;
    fs::write(src.join("sub/b"), b"remove")?;
    let f = temp.path().join("origin.zyl");
    let out = temp.path().join("new.zyl");
    let pw = Some(b"pass".as_slice());
    pack(&src, &f, 5, pw)?;
    let old = fs::read(&f)?;
    let plan = serde_json::from_value::<Vec<edit::Change>>(serde_json::json!([
    {"op":"rename","name":"sub","target":"new"},
    {"op":"delete","name":"new/b"},
    {"op":"copy","name":"new/a","target":"nested/sub/copy"},
    {"op":"file","name":"blank"},
    {"op":"folder","name":"empty"},
    {"op":"replace","name":"new/a","target":src.join("sub/b")},
    {"op":"add","name":"extra","target":src.join("sub/a")},
    {"op":"merge","name":"new","target":src.join("sub")}
    ]))?;
    edit::apply(&f, &out, &plan, pw)?;
    let dir = temp.path().join("output");
    unpack(&out, Some(&dir), false, pw)?;
    assert_eq!(fs::read(dir.join("nested/sub/copy"))?, b"ok");
    assert_eq!(fs::read(dir.join("new/b"))?, b"remove");
    assert!(!dir.join("sub").exists() && dir.join("empty").is_dir());
    assert_eq!(fs::read(&f)?, old);
    let invalid =
        serde_json::from_str::<Vec<edit::Change>>(r#"[{"op":"delete","name":"../dir"}]"#)?;
    let target = temp.path().join("invalid.zyl");
    assert!(edit::apply(&f, &target, &invalid, pw).is_err());
    assert!(!target.exists());
    Ok(())
}
