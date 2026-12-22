//! Проверка совпадений по размеру, SHA-256 и полному сравнению байтов.
//! Неоднозначные имена исключаются. Модуль никогда не удаляет записи.
use super::Entry;
use anyhow::{Result, ensure};
use sha2::{Digest, Sha256};
use std::{
    collections::HashMap,
    fs::File,
    io::{self, Read, Seek, Write},
    path::Path,
};

struct Compare<'a>(&'a mut File);
impl Write for Compare<'_> {
    fn write(&mut self, bytes: &[u8]) -> io::Result<usize> {
        let mut buf = [0; 32768];
        for chunk in bytes.chunks(buf.len()) {
            self.0.read_exact(&mut buf[..chunk.len()])?;
            if &buf[..chunk.len()] != chunk {
                return Err(io::Error::other("content mismatch"));
            }
        }
        Ok(bytes.len())
    }
    fn flush(&mut self) -> io::Result<()> {
        Ok(())
    }
}
struct Source<'a> {
    path: &'a Path,
    zip: Option<zip::ZipArchive<File>>,
}
impl Source<'_> {
    fn copy(&mut self, e: &Entry, out: &mut dyn Write) -> Result<()> {
        crate::control::checkpoint()?;
        if let Some(z) = &mut self.zip {
            let mut f = z.by_index(e.index)?;
            ensure!(io::copy(&mut f, out)? == e.size);
        } else {
            crate::viewer::read(self.path, &e.name, None, out)?;
        }
        Ok(())
    }
}
pub(super) fn find(path: &Path, items: Vec<Entry>, exact: bool) -> Result<serde_json::Value> {
    let mut src = Source {
        path,
        zip: if exact {
            Some(zip::ZipArchive::new(File::open(path)?)?)
        } else {
            None
        },
    };
    let mut counts = HashMap::new();
    let mut names = HashMap::new();
    let key = |s: &str| s.replace('\\', "/").to_lowercase();
    for e in items.iter().filter(|e| !e.directory) {
        *counts.entry(e.size).or_insert(0usize) += 1;
        *names.entry(key(&e.name)).or_insert(0usize) += 1;
    }
    let mut skipped = 0;
    let mut sets = HashMap::<(u64, String), Vec<Entry>>::new();
    for e in items.into_iter().filter(|e| !e.directory) {
        if e.special || e.encrypted || names[&key(&e.name)] != 1 {
            skipped += 1;
            continue;
        }
        if counts[&e.size] < 2 {
            continue;
        }
        let mut hash = Sha256::new();
        src.copy(&e, &mut hash)?;
        sets.entry((e.size, format!("{:x}", hash.finalize())))
            .or_default()
            .push(e);
    }
    let (mut extra, mut size, mut packed) = (0, 0, 0);
    let mut groups = vec![];
    for ((len, hash), mut set) in sets {
        if set.len() < 2 {
            continue;
        }
        set.sort_by(|a, b| a.name.cmp(&b.name));
        let mut reference = tempfile::tempfile()?;
        src.copy(&set[0], &mut reference)?;
        ensure!(reference.metadata()?.len() == len);
        for e in &set[1..] {
            reference.rewind()?;
            src.copy(e, &mut Compare(&mut reference))?;
            ensure!(reference.stream_position()? == len);
        }
        let saved = (set.len() - 1) as u64 * len;
        let compressed = set.iter().map(|e| e.packed).sum::<u64>()
            - set.iter().map(|e| e.packed).max().unwrap_or(0);
        extra += set.len() - 1;
        size += saved;
        packed += compressed;
        let paths: Vec<_> = set.into_iter().map(|e| e.name).collect();
        groups.push((
            std::cmp::Reverse(saved),
            paths[0].clone(),
            serde_json::json!({
            "FileSize":len,"SHA256":hash,"Size":saved,"Packed":compressed,"Paths":paths}),
        ));
    }
    groups.sort_by(|a, b| a.0.cmp(&b.0).then(a.1.cmp(&b.1)));
    Ok(
        serde_json::json!({"Extra":extra,"Size":size,"Packed":packed,"Exact":exact,"Skipped":skipped,
    "Groups":groups.into_iter().map(|(_,_,g)|g).collect::<Vec<_>>() }),
    )
}
