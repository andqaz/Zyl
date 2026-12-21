//! Повторная уборка на Windows. Проверяет том, идентификаторы объектов
//! и время создания. Удаляет по тому же дескриптору, который проверен.
use sha2::{Digest, Sha256};
use std::{
    fs::File,
    io,
    os::windows::{fs::OpenOptionsExt, io::AsRawHandle},
    path::Path,
};
use windows_sys::Win32::Storage::FileSystem::*;

fn key(dir: &File, file: &File) -> io::Result<String> {
    let mut hash = Sha256::new();
    for (handle, kind) in [(dir, FILE_ATTRIBUTE_DIRECTORY), (file, 0)] {
        let mut info = BY_HANDLE_FILE_INFORMATION::default();
        // Дескрипторы принадлежат File и живы до конца проверки.
        if unsafe { GetFileInformationByHandle(handle.as_raw_handle(), &mut info) } == 0 {
            return Err(io::Error::last_os_error());
        }
        if info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT) != kind
            || (kind == 0 && info.nNumberOfLinks != 1)
        {
            return Err(io::ErrorKind::InvalidData.into());
        }
        for n in [
            info.dwVolumeSerialNumber,
            info.nFileIndexHigh,
            info.nFileIndexLow,
            info.ftCreationTime.dwHighDateTime,
            info.ftCreationTime.dwLowDateTime,
        ] {
            hash.update(n.to_le_bytes());
        }
    }
    Ok(format!("{:x}", hash.finalize()))
}

fn directory(path: &Path) -> io::Result<File> {
    File::options()
        .access_mode(FILE_READ_ATTRIBUTES)
        .share_mode(FILE_SHARE_READ | FILE_SHARE_WRITE)
        .custom_flags(FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT)
        .open(path)
}

pub(super) fn identity(dir: &Path, file: &File) -> io::Result<String> {
    key(&directory(dir)?, file)
}

pub(super) fn remove(dir: &Path, name: &str, id: &str) -> io::Result<()> {
    let parent = directory(dir)?;
    let file = File::options()
        .access_mode(FILE_READ_ATTRIBUTES | DELETE)
        .share_mode(0)
        .custom_flags(FILE_FLAG_OPEN_REPARSE_POINT)
        .open(dir.join(name))?;
    if key(&parent, &file)? != id {
        return Err(io::ErrorKind::InvalidData.into());
    }
    let disposition = FILE_DISPOSITION_INFO { DeleteFile: true };
    // Буфер имеет размер FILE_DISPOSITION_INFO и жив на всём вызове.
    if unsafe {
        SetFileInformationByHandle(
            file.as_raw_handle(),
            FileDispositionInfo,
            (&raw const disposition).cast(),
            size_of::<FILE_DISPOSITION_INFO>() as u32,
        )
    } == 0
    {
        return Err(io::Error::last_os_error());
    }
    Ok(())
}
