//! Передача владения каталогом 7z без ожидания инициализации второго CLI.
//! Имя связано с PID и временем запуска помощника. По каналу передаются
//! только случайный суффикс и идентификатор уже созданного каталога.
use super::{PROGRAM, Workspace};
use anyhow::{Context, Result, ensure};
use std::{
    fs::File,
    io::{self, Read, Write},
    os::windows::{fs::OpenOptionsExt, io::AsRawHandle, process::CommandExt},
    path::Path,
    process::{Command, Stdio},
};
use windows_sys::Win32::{
    Foundation::{FILETIME, HANDLE},
    Storage::FileSystem::{
        BY_HANDLE_FILE_INFORMATION, FILE_ATTRIBUTE_DIRECTORY, FILE_ATTRIBUTE_REPARSE_POINT,
        FILE_FLAG_BACKUP_SEMANTICS, FILE_FLAG_OPEN_REPARSE_POINT, FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ, FILE_SHARE_WRITE, GetFileInformationByHandle,
    },
    System::Threading::{DETACHED_PROCESS, GetCurrentProcess, GetProcessTimes},
};

pub(super) const FLAG: &str = "--guard-seven-workspace";
const SUFFIX: usize = 20;

fn prefix(id: u32, process: HANDLE) -> io::Result<String> {
    let [mut start, mut end, mut kernel, mut user] = [FILETIME::default(); 4];
    // Дескриптор принадлежит живому Child либо текущему процессу.
    if unsafe { GetProcessTimes(process, &mut start, &mut end, &mut kernel, &mut user) } == 0 {
        return Err(io::Error::last_os_error());
    }
    Ok(format!(
        ".zyl-work-{id:x}-{:08x}{:08x}-",
        start.dwHighDateTime, start.dwLowDateTime
    ))
}

pub(super) fn identify(path: &Path) -> Result<(File, [u8; 12])> {
    let file = File::options()
        .access_mode(FILE_READ_ATTRIBUTES)
        .share_mode(FILE_SHARE_READ | FILE_SHARE_WRITE)
        .custom_flags(FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT)
        .open(path)?;
    let mut info = BY_HANDLE_FILE_INFORMATION::default();
    // Файл остаётся открытым без FILE_SHARE_DELETE до завершения проверки.
    if unsafe { GetFileInformationByHandle(file.as_raw_handle(), &mut info) } == 0 {
        return Err(io::Error::last_os_error().into());
    }
    ensure!(
        info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)
            == FILE_ATTRIBUTE_DIRECTORY
    );
    let mut key = [0; 12];
    for (chunk, value) in key.as_chunks_mut::<4>().0.iter_mut().zip([
        info.dwVolumeSerialNumber,
        info.nFileIndexHigh,
        info.nFileIndexLow,
    ]) {
        chunk.copy_from_slice(&value.to_le_bytes());
    }
    Ok((file, key))
}

/// Запускает уборку до первой записи данных. Если передача не удалась,
/// временный каталог ещё пуст и принадлежит локальному TempDir.
pub(crate) fn start(parent: &Path) -> Result<Workspace> {
    // Сетевые и виртуальные ФС могут не выдавать идентификаторы каталогов.
    super::deferred::sweep(parent);
    start_guard(parent)
        .or_else(|error| Workspace::start(parent).with_context(|| format!("7z guard: {error}")))
}

fn start_guard(parent: &Path) -> Result<Workspace> {
    let Some(exe) = PROGRAM.get() else {
        return Workspace::start(parent);
    };
    let child = Command::new(exe)
        .creation_flags(DETACHED_PROCESS)
        .arg(FLAG)
        .arg(parent)
        .stdin(Stdio::piped())
        .stdout(Stdio::null())
        .spawn()?;
    let mut owner = Workspace {
        path: parent.to_owned(),
        child: Some(child),
        ticket: Default::default(),
    };
    let child = owner.child.as_mut().context("missing workspace guard")?;
    let name = prefix(child.id(), child.as_raw_handle())?;
    let owned = tempfile::Builder::new()
        .prefix(&name)
        .rand_bytes(SUFFIX)
        .tempdir_in(parent)?;
    let suffix = owned
        .path()
        .file_name()
        .and_then(|x| x.to_str())
        .and_then(|x| x.strip_prefix(&name))
        .context("workspace suffix")?;
    ensure!(suffix.len() == SUFFIX && suffix.bytes().all(|b| b.is_ascii_alphanumeric()));
    let (_guard, key) = identify(owned.path())?;
    let mut packet = [0; SUFFIX + 12];
    packet[..SUFFIX].copy_from_slice(suffix.as_bytes());
    packet[SUFFIX..].copy_from_slice(&key);
    child
        .stdin
        .as_mut()
        .context("workspace pipe")?
        .write_all(&packet)?;
    owner.path = owned.keep();
    Ok(owner)
}

/// При EOF проверяет принадлежность каталога этому запуску перед уборкой.
pub(super) fn guard(parent: &Path) -> Result<()> {
    let mut packet = [0; SUFFIX + 12];
    let mut input = io::stdin().lock();
    if let Err(e) = input.read_exact(&mut packet) {
        if e.kind() == io::ErrorKind::UnexpectedEof {
            return Ok(());
        }
        return Err(e.into());
    }
    let suffix = std::str::from_utf8(&packet[..SUFFIX])?;
    ensure!(suffix.bytes().all(|b| b.is_ascii_alphanumeric()));
    // Псевдодескриптор текущего процесса не требует закрытия.
    let name = prefix(std::process::id(), unsafe { GetCurrentProcess() })?;
    let path = parent.join(name + suffix);
    let mut signal = [0];
    if input.read(&mut signal)? != 0 {
        // Родитель уже удалил пустую папку. EOF без сигнала означает сбой.
        ensure!(
            signal == [1] && !path.try_exists()?,
            "unexpected workspace command"
        );
        return Ok(());
    }
    cleanup(&path, &packet[SUFFIX..], true)
}

/// После успешной публикации дожидаться завершения процесса уже не требуется,
/// если удалена собственная пустая папка. При сбое остаётся обычный протокол EOF.
pub(crate) fn finish_empty(mut owner: Workspace) {
    if let Some(child) = owner.child.as_mut()
        && let Ok(name) = prefix(child.id(), child.as_raw_handle())
        && owner
            .path
            .file_name()
            .and_then(|s| s.to_str())
            .is_some_and(|s| s.starts_with(&name))
        && std::fs::remove_dir(&owner.path).is_ok()
        && let Some(mut pipe) = child.stdin.take()
        && pipe.write_all(&[1]).is_ok()
    {
        drop(owner.child.take());
    }
}

/// Закрепляет исходный каталог на время удаления. Быстрый протокол 7z
/// допускает внутри рабочей папки только вложенные деревья.
pub(super) fn cleanup(path: &Path, expected: &[u8], directories_only: bool) -> Result<()> {
    let (guard, key) = identify(path)?;
    ensure!(key == expected, "workspace identity changed");
    // Проверенную папку нельзя переименовать, пока удаляется содержимое.
    // После закрытия дескриптора допускается только удаление пустой папки.
    super::retry_cleanup(|| {
        for child in std::fs::read_dir(path)? {
            let child = child?;
            if child.file_type()?.is_dir() {
                std::fs::remove_dir_all(child.path())?;
            } else if directories_only {
                return Err(io::ErrorKind::InvalidData.into());
            } else {
                std::fs::remove_file(child.path())?;
            }
        }
        Ok(())
    })?;
    drop(guard);
    super::retry_cleanup(|| std::fs::remove_dir(path))?;
    Ok(())
}
