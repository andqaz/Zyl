//! Уборка однофайловой распаковки Unix без повторной загрузки CLI.
//! После fork используются только безопасные для сигнального обработчика
//! системные вызовы. Дочерний процесс не обходит дерево и не следует ссылкам.
use anyhow::Result;
use std::{
    ffi::CString,
    fs::File,
    io::{self, Read},
    os::unix::{ffi::OsStrExt, io::AsRawFd, net::UnixStream},
    path::Path,
};

/// Держит канал открытым до публикации или отказа от извлечения.
pub(crate) struct Stage {
    dir: std::path::PathBuf,
    pipe: Option<UnixStream>,
    pid: libc::pid_t,
}

impl Stage {
    /// Закрытый каталог для общего обработчика файлов.
    pub(crate) fn path(&self) -> &Path {
        &self.dir
    }
}

impl Drop for Stage {
    fn drop(&mut self) {
        drop(self.pipe.take());
        // Не оставляем зомби и не забираем статусы других дочерних процессов.
        while unsafe { libc::waitpid(self.pid, std::ptr::null_mut(), 0) } < 0 {
            if io::Error::last_os_error().kind() != io::ErrorKind::Interrupted {
                break;
            }
        }
    }
}

/// Возвращает None для вложенных путей и вызовов вне CLI.
pub(crate) fn start(parent: &Path, name: &str) -> Result<Option<Stage>> {
    if super::PROGRAM.get().is_none()
        || name.contains(['/', '\\'])
        || matches!(name, "" | "." | "..")
    {
        return Ok(None);
    }
    let file = CString::new(name)?;
    super::deferred::sweep(parent);
    let mut token = [0; 16];
    File::open("/dev/urandom")?.read_exact(&mut token)?;
    let dir = parent.join(format!(".zyl-work-{:032x}", u128::from_ne_bytes(token)));
    let path = CString::new(dir.as_os_str().as_bytes())?;
    let (reader, mut writer) = UnixStream::pair()?;
    let (rx, tx) = (reader.as_raw_fd(), writer.as_raw_fd());
    let (folder, entry) = (path.as_ptr(), file.as_ptr());
    let mut before = std::mem::MaybeUninit::<libc::stat>::uninit();
    let mut after = std::mem::MaybeUninit::<libc::stat>::uninit();
    // После fork указатели принадлежат копии адресного пространства.
    // Нельзя запускать деструкторы Rust, выделять память или брать блокировки.
    let pid = unsafe { libc::fork() };
    if pid == 0 {
        unsafe {
            libc::close(tx);
            if libc::mkdir(folder, 0o700) != 0 {
                libc::_exit(1);
            }
            let fd = libc::open(
                folder,
                libc::O_RDONLY | libc::O_DIRECTORY | libc::O_NOFOLLOW,
            );
            if fd < 0 || libc::fstat(fd, before.as_mut_ptr()) != 0 {
                libc::rmdir(folder);
                libc::_exit(1);
            }
            let byte = 1u8;
            // Запись разрешена только после подтверждения владения каталогом.
            if libc::send(rx, (&raw const byte).cast(), 1, libc::MSG_NOSIGNAL) == 1 {
                // При смерти до получения подтверждения Linux возвращает
                // ECONNRESET вместо EOF. Оба события означают закрытие канала.
                let mut event = libc::pollfd {
                    fd: rx,
                    events: libc::POLLIN,
                    revents: 0,
                };
                while libc::poll(&raw mut event, 1, -1) < 0 {
                    if io::Error::last_os_error().raw_os_error() != Some(libc::EINTR) {
                        libc::_exit(1);
                    }
                }
            }
            if libc::lstat(folder, after.as_mut_ptr()) == 0 {
                let a = before.assume_init_ref();
                let b = after.assume_init_ref();
                // Если каталог уже опубликован, не трогаем файл даже по fd.
                if a.st_dev == b.st_dev && a.st_ino == b.st_ino {
                    libc::unlinkat(fd, entry, 0);
                    libc::rmdir(folder);
                }
            }
            libc::_exit(0);
        }
    }
    if pid < 0 {
        return Ok(None);
    }
    drop(reader);
    let ready = writer.read_exact(&mut [0]);
    let stage = Stage {
        dir,
        pipe: Some(writer),
        pid,
    };
    match ready {
        Ok(()) => Ok(Some(stage)),
        Err(e) if e.kind() == io::ErrorKind::UnexpectedEof => Ok(None),
        Err(e) => Err(e.into()),
    }
}
