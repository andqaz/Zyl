//! Хеширование файлов и сверка внешних манифестов без открытия путей из JSON.
use anyhow::{Result, bail, ensure};
use rayon::prelude::*;
use serde::de::{Deserializer, Error, MapAccess, Visitor};
use sha2::{Digest, Sha256, Sha512};
use std::{
    collections::BTreeMap,
    fs::File,
    io::{self, Read},
    path::Path,
};
/// Считает контрольную сумму обычного файла. MD5 и CRC32 предназначены для совместимости.
pub fn hash(path: &Path, algorithm: &str) -> Result<String> {
    ensure!(path.symlink_metadata()?.is_file(), "not a regular file");
    let mut f = File::open(path)?;
    let before = f.metadata()?;
    let digest = match algorithm.to_ascii_lowercase().as_str() {
        "sha256" => {
            let mut h = Sha256::new();
            io::copy(&mut f, &mut h)?;
            format!("{:x}", h.finalize())
        }
        "sha512" => {
            let mut h = Sha512::new();
            io::copy(&mut f, &mut h)?;
            format!("{:x}", h.finalize())
        }
        "md5" => {
            let mut h = md5::Md5::new();
            io::copy(&mut f, &mut h)?;
            format!("{:x}", h.finalize())
        }
        "crc32" => {
            let mut h = zyl_codecs::crc32::Hasher::new();
            let mut buf = [0; 65536];
            loop {
                let n = f.read(&mut buf)?;
                if n == 0 {
                    break;
                }
                h.update(&buf[..n])
            }
            format!("{:08x}", h.finalize())
        }
        _ => bail!("unknown algorithm"),
    };
    let after = f.metadata()?;
    ensure!(
        before.len() == after.len() && before.modified()? == after.modified()?,
        "file changed"
    );
    Ok(digest)
}
type Sums = BTreeMap<String, String>;
struct Manifest;
impl<'de> Visitor<'de> for Manifest {
    type Value = Sums;
    fn expecting(&self, fmt: &mut std::fmt::Formatter) -> std::fmt::Result {
        fmt.write_str("SHA-256 manifest")
    }
    fn visit_map<M: MapAccess<'de>>(self, mut entries: M) -> Result<Sums, M::Error> {
        let mut expected = Sums::new();
        while let Some((name, value)) = entries.next_entry::<String, String>()? {
            if value.len() != 64
                || !value.bytes().all(|b| b.is_ascii_hexdigit())
                || name.split('/').any(|p| crate::validate(p).is_err())
                || expected.insert(name, value.to_ascii_lowercase()).is_some()
            {
                return Err(M::Error::custom("invalid or duplicate entry"));
            }
        }
        Ok(expected)
    }
}
fn collect(root: &Path, input: Option<&Path>) -> Result<Sums> {
    ensure!(root.is_dir());
    let skip = input.map(Path::canonicalize).transpose()?;
    let mut files = vec![];
    crate::pack::walk(root, &mut |path, name, m, up| {
        if !up && m.is_file() && (skip.is_none() || Some(path.canonicalize()?) != skip) {
            files.push((name.to_owned(), path.to_owned()))
        }
        Ok(())
    })?;
    files
        .into_par_iter()
        .map(|(name, p)| Ok((name, hash(&p, "sha256")?)))
        .collect::<Result<Sums>>()
}
/// Сохраняет JSON контрольных сумм в новый файл после завершения обхода.
pub fn save_manifest(root: &Path, dest: &Path) -> Result<()> {
    let sums = collect(root, None)?;
    let mut tmp = tempfile::NamedTempFile::new_in(crate::parent(dest)?)?;
    serde_json::to_writer(&mut tmp, &sums)?;
    tmp.as_file().sync_all()?;
    tmp.persist_noclobber(dest)?;
    Ok(())
}
/// Печатает JSON для интерфейса либо завершает проверку ошибкой при расхождениях.
pub fn manifest(root: &Path, input: Option<&Path>, strict: bool) -> Result<()> {
    let sums = collect(root, input)?;
    let Some(path) = input else {
        serde_json::to_writer(io::stdout().lock(), &sums)?;
        return Ok(());
    };
    let mut parser = serde_json::Deserializer::from_reader(io::BufReader::new(File::open(path)?));
    let mut expected = (&mut parser).deserialize_map(Manifest)?;
    parser.end()?;
    let mut matched = 0;
    let mut extra = vec![];
    let mut changed = vec![];
    for (k, v) in sums {
        match expected.remove(&k) {
            None => extra.push(k),
            Some(s) if s == v => matched += 1,
            _ => changed.push(k),
        }
    }
    if strict {
        ensure!(
            expected.is_empty() && extra.is_empty() && changed.is_empty(),
            "manifest mismatch"
        );
        println!("SHA-256 OK: {matched}")
    } else {
        println!(
            "{}",
            serde_json::json!({"Matched":matched,"Extra":extra,"Changed":changed,"Missing":expected.keys().collect::<Vec<_>>() })
        )
    }
    Ok(())
}
