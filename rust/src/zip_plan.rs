//! Снимок различий с ZIP. Хеш всего плана и хеши файлов связывают выбор в окне
//! с проверенной версией данных. Имена из плана никогда не открываются напрямую.
use anyhow::{Context, Result, ensure};
use byteorder::{LittleEndian as Le, ReadBytesExt};
use serde::Deserialize;
use sha2::{Digest, Sha256};
use std::{
    collections::BTreeMap,
    fs::File,
    io::{self, Read, Write},
    path::Path,
};
const MAGIC: &[u8; 8] = b"ZYLPLAN\x01";
pub(crate) const ADD: u8 = 1;
pub(crate) const REPLACE: u8 = 2;
pub(crate) const DELETE: u8 = 3;
pub(crate) type Changes = BTreeMap<String, (u8, [u8; 32])>;
#[derive(Deserialize, Default)]
#[serde(default, rename_all = "PascalCase", deny_unknown_fields)]
struct Selection {
    #[serde(alias = "add")]
    add: Vec<String>,
    #[serde(alias = "replace")]
    replace: Vec<String>,
    #[serde(alias = "delete")]
    delete: Vec<String>,
}
pub(crate) fn digest(r: &mut impl Read) -> Result<[u8; 32]> {
    let mut hash = Sha256::new();
    io::copy(r, &mut hash)?;
    Ok(hash.finalize().into())
}
fn encode(file: &Path, archive: &str, changes: &Changes) -> Result<()> {
    let mut tmp = tempfile::NamedTempFile::new_in(crate::parent(file)?)?;
    let mut h = Sha256::new();
    {
        let mut write = |b: &[u8]| -> io::Result<()> {
            h.update(b);
            tmp.write_all(b)
        };
        write(MAGIC)?;
        write(&0u64.to_le_bytes())?;
        write(archive.as_bytes())?;
        for (name, (op, hash)) in changes {
            write(&[*op])?;
            write(&u16::try_from(name.len())?.to_le_bytes())?;
            write(hash)?;
            write(name.as_bytes())?
        }
    }
    tmp.write_all(&h.finalize())?;
    tmp.as_file().sync_all()?;
    tmp.persist_noclobber(file)?;
    Ok(())
}
/// Сверяет файлы архива и каталога по SHA-256. План доступен только для обычного ZIP.
pub fn compare(src: &Path, dir: &Path, plan: Option<&Path>, password: Option<&[u8]>) -> Result<()> {
    let before = crate::checksums::hash(src, "sha256")?;
    let mut expected = BTreeMap::new();
    let plain = src
        .extension()
        .is_some_and(|e| e.eq_ignore_ascii_case("zip"));
    if plain {
        let mut archive = zip::ZipArchive::new(File::open(src)?)?;
        let encoding = crate::zip_names::Names::detect(&mut archive)?;
        for i in 0..archive.len() {
            let mut e = if let Some(p) = password {
                archive.by_index_decrypt(i, p)?
            } else {
                archive.by_index(i)?
            };
            if e.is_dir() {
                continue;
            }
            ensure!(e.is_file() && !e.is_symlink());
            let name = encoding.name(e.name_raw(), e.name())?;
            for part in name.split('/') {
                crate::validate(part)?
            }
            ensure!(expected.insert(name, digest(&mut e)?).is_none());
        }
    } else {
        let workspace = crate::workspace::Workspace::start(&std::env::temp_dir())?;
        let temp = tempfile::tempdir_in(workspace.path())?;
        let root = temp.path().join("files");
        crate::unpack(src, Some(&root), false, password)?;
        crate::pack::walk(&root, &mut |path, name, m, _| {
            if m.is_file() {
                expected.insert(name.to_owned(), digest(&mut File::open(path)?)?);
            }
            Ok(())
        })?;
    }
    let mut changes = Changes::new();
    let mut matched = 0usize;
    let original = src.canonicalize()?;
    crate::pack::walk(dir, &mut |path, name, m, _| {
        if m.is_file() && path.canonicalize()? != original {
            let sum = digest(&mut File::open(path)?)?;
            match expected.remove(name) {
                None => {
                    changes.insert(name.to_owned(), (ADD, sum));
                }
                Some(old) if old != sum => {
                    changes.insert(name.to_owned(), (REPLACE, sum));
                }
                _ => matched += 1,
            }
        }
        Ok(())
    })?;
    for name in expected.keys() {
        changes.insert(name.clone(), (DELETE, [0; 32]));
    }
    ensure!(
        crate::checksums::hash(src, "sha256")? == before,
        "archive changed"
    );
    if let Some(p) = plan.filter(|_| plain && password.is_none()) {
        encode(p, &before, &changes)?
    }
    let names = |op| {
        changes
            .iter()
            .filter_map(|(name, (kind, _))| (*kind == op).then_some(name))
            .collect::<Vec<_>>()
    };
    println!(
        "{}",
        serde_json::json!({"Matched":matched,"Missing":names(DELETE),"Changed":names(REPLACE),"Extra":names(ADD)})
    );
    Ok(())
}
pub(crate) fn selected(plan: &Path, choice: &Path, hash: &str) -> Result<Changes> {
    let selection: Selection = serde_json::from_reader(File::open(choice)?.take(16 << 20))?;
    let mut want = BTreeMap::new();
    for (action, keys) in [
        (ADD, selection.add),
        (REPLACE, selection.replace),
        (DELETE, selection.delete),
    ] {
        for name in keys {
            ensure!(want.insert(name, action).is_none(), "duplicate selection")
        }
    }
    ensure!(!want.is_empty());
    let mut bytes = vec![];
    File::open(plan)?
        .take((128 << 20) + 1)
        .read_to_end(&mut bytes)?;
    ensure!((112..=128 << 20).contains(&bytes.len()));
    let (data, sum) = bytes.split_at(bytes.len() - 32);
    ensure!(
        Sha256::digest(data)[..] == *sum
            && data.starts_with(MAGIC)
            && &data[16..80] == hash.as_bytes(),
        "stale or corrupt ZIP plan"
    );
    let mut input = &data[80..];
    let mut changes = Changes::new();
    while !input.is_empty() {
        let op = input.read_u8()?;
        let n = input.read_u16::<Le>()? as usize;
        let mut sum = [0; 32];
        input.read_exact(&mut sum)?;
        let name = std::str::from_utf8(input.get(..n).context("truncated name")?)?;
        input = &input[n..];
        if let Some(action) = want.remove(name) {
            ensure!(op == action);
            changes.insert(name.to_owned(), (op, sum));
        }
    }
    ensure!(want.is_empty(), "selection is absent from plan");
    Ok(changes)
}
