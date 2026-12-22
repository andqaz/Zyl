//! Проверяет inode каталога и файла без перехода по ссылкам.
//! Удаление привязано к открытому дескриптору каталога.
use rustix::fs::{AtFlags, Mode, OFlags, open, openat, unlinkat};
use sha2::{Digest, Sha256};
use std::{fs::File, io, os::unix::fs::MetadataExt, path::Path};

fn directory(dir: &Path) -> io::Result<File> {
    Ok(open(
        dir,
        OFlags::DIRECTORY | OFlags::NOFOLLOW | OFlags::CLOEXEC,
        Mode::empty(),
    )?
    .into())
}

fn key(dir: &File, file: &File) -> io::Result<String> {
    let a = dir.metadata()?;
    let b = file.metadata()?;
    if !b.is_file() || b.nlink() != 1 || a.dev() != b.dev() || a.uid() != b.uid() {
        return Err(io::ErrorKind::InvalidData.into());
    }
    let mut hash = Sha256::new();
    // Времена создания отличают повторное использование того же inode.
    // На ФС без времени создания отложенную уборку не разрешаем.
    for meta in [&a, &b] {
        let born = meta
            .created()?
            .duration_since(std::time::UNIX_EPOCH)
            .map_err(io::Error::other)?;
        hash.update(born.as_nanos().to_le_bytes());
    }
    for value in [a.dev(), a.ino(), b.ino(), a.uid() as u64] {
        hash.update(value.to_le_bytes());
    }
    Ok(format!("{:x}", hash.finalize()))
}

pub(super) fn identity(dir: &Path, file: &File) -> io::Result<String> {
    key(&directory(dir)?, file)
}

pub(super) fn remove(dir: &Path, name: &str, id: &str) -> io::Result<()> {
    let parent = directory(dir)?;
    let file = File::from(openat(
        &parent,
        name,
        OFlags::RDONLY | OFlags::NOFOLLOW | OFlags::CLOEXEC | OFlags::NONBLOCK,
        Mode::empty(),
    )?);
    if key(&parent, &file)? != id {
        return Err(io::ErrorKind::InvalidData.into());
    }
    unlinkat(&parent, name, AtFlags::empty())?;
    Ok(())
}
