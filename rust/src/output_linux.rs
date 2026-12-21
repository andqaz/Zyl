//! Создание соседних файлов через один дескриптор каталога на Linux.
//! Каждый потребитель очереди владеет своим дескриптором, сохраняя
//! эксклюзивное создание файлов при извлечении в рабочее дерево.
use rustix::fs::{Mode, OFlags, open, openat};
use std::{
    fs::File,
    io,
    path::{Path, PathBuf},
};

#[derive(Default)]
pub(crate) struct Directory {
    active: Option<(PathBuf, File)>,
}

impl Directory {
    /// Открывает только новое имя. Ошибки пути или файловой системы
    /// передаются потребителю, который прекращает публикацию дерева.
    pub(crate) fn create(&mut self, path: &Path) -> io::Result<File> {
        let parent = path.parent().ok_or(io::ErrorKind::InvalidInput)?;
        let name = path.file_name().ok_or(io::ErrorKind::InvalidInput)?;
        let dir = match &self.active {
            Some((cached, fd)) if cached.as_os_str() == parent.as_os_str() => fd,
            _ => {
                let flags = OFlags::PATH | OFlags::DIRECTORY | OFlags::NOFOLLOW | OFlags::CLOEXEC;
                let fd = open(parent, flags, Mode::empty())?;
                &self.active.insert((parent.to_owned(), fd.into())).1
            }
        };
        let flags =
            OFlags::WRONLY | OFlags::CREATE | OFlags::EXCL | OFlags::CLOEXEC | OFlags::NOFOLLOW;
        Ok(openat(dir, name, flags, Mode::from_raw_mode(0o666))?.into())
    }
}
