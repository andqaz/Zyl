//! Публикация томов последовательно от последнего к первому. После сбоя
//! принимаются только побайтно совпадающие части, чужой файл не заменяется.
use crate::{publish, session::Options, volumes};
use anyhow::{Result, ensure};
use std::{
    fs::File,
    io::{BufReader, Read},
    path::Path,
};

fn same(a: &Path, b: &Path) -> Result<bool> {
    let m = a.symlink_metadata()?;
    if !m.is_file() || m.len() != b.metadata()?.len() {
        return Ok(false);
    }
    let mut a = BufReader::new(File::open(a)?);
    let mut b = BufReader::new(File::open(b)?);
    let mut x = [0; 65536];
    let mut y = [0; 65536];
    loop {
        let n = a.read(&mut x)?;
        if n == 0 {
            return Ok(b.read(&mut y)? == 0);
        }
        b.read_exact(&mut y[..n])?;
        if x[..n] != y[..n] {
            return Ok(false);
        }
    }
}
fn place(candidate: &Path, dest: &Path, resume: bool) -> Result<()> {
    if resume && dest.try_exists()? {
        ensure!(
            same(dest, candidate)?,
            "existing output differs: {}",
            dest.display()
        );
    } else {
        publish::directory(candidate, dest, false, false)?;
    }
    Ok(())
}
pub(crate) fn commit(
    ready: &Path,
    dest: &Path,
    scratch: &Path,
    o: Options,
    password: Option<&[u8]>,
) -> Result<()> {
    let staged = scratch.join("split.zyl");
    let mut input = ready.to_owned();
    let mut parts = 0;
    if o.volume != 0 {
        let f = File::open(ready)?;
        parts = f.metadata()?.len().div_ceil(o.volume);
        ensure!(parts > 0 && parts <= 100000);
        for n in 1..=parts + 1 {
            if !o.resume || n > parts {
                ensure!(!volumes::name(dest, n).try_exists()?, "existing volume")
            }
        }
        volumes::publish(f, &staged, o.volume, scratch)?;
        input = volumes::name(&staged, 1);
    }
    if let Some(parity) = o.parity {
        let rec = scratch.join("check.rec");
        crate::recovery::protect(&input, &rec, parity, password)?;
        let mut name = dest.as_os_str().to_owned();
        name.push(".rec");
        place(&rec, Path::new(&name), o.resume)?;
    }
    if parts == 0 {
        place(ready, dest, o.resume)?;
    } else {
        for n in (1..=parts).rev() {
            place(
                &volumes::name(&staged, n),
                &volumes::name(dest, n),
                o.resume,
            )?;
        }
    }
    Ok(())
}
