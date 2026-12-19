//! Создание обычных файлов NTFS относительно открытой папки.
//! Дескриптор используется только одним писателем и только внутри рабочего
//! дерева, до размещения ссылок. Передаём ядру одно проверенное имя.
use std::{
    fs::File,
    io,
    os::windows::{
        ffi::OsStrExt,
        fs::OpenOptionsExt,
        io::{AsRawHandle, FromRawHandle},
    },
    path::{Path, PathBuf},
    ptr,
};
use windows_sys::{
    Wdk::{
        Foundation::OBJECT_ATTRIBUTES,
        Storage::FileSystem::{
            FILE_CREATE, FILE_NON_DIRECTORY_FILE, FILE_OPEN_REPARSE_POINT,
            FILE_SYNCHRONOUS_IO_NONALERT, NtCreateFile,
        },
    },
    Win32::{
        Foundation::{OBJ_CASE_INSENSITIVE, RtlNtStatusToDosError, UNICODE_STRING},
        Storage::FileSystem::{
            FILE_ATTRIBUTE_NORMAL, FILE_FLAG_BACKUP_SEMANTICS, FILE_FLAG_OPEN_REPARSE_POINT,
            FILE_GENERIC_WRITE, FILE_SHARE_READ, FILE_SHARE_WRITE, FILE_TRAVERSE,
        },
        System::IO::IO_STATUS_BLOCK,
    },
};

#[derive(Default)]
pub(super) struct Directory {
    active: Option<(PathBuf, File)>,
    wide: Vec<u16>,
}

impl Directory {
    /// Создаёт новый файл без перезаписи, не переходя через конечную ссылку.
    /// Обычный путь остаётся доступен на томах без открытия родителя.
    pub(super) fn create(&mut self, path: &Path) -> io::Result<File> {
        let parent = path.parent().ok_or(io::ErrorKind::InvalidInput)?;
        let leaf = path.file_name().ok_or(io::ErrorKind::InvalidInput)?;
        let folder = match &self.active {
            Some((dir, file)) if dir.as_os_str() == parent.as_os_str() => file,
            _ => {
                let handle = File::options()
                    .access_mode(FILE_TRAVERSE)
                    .share_mode(FILE_SHARE_READ | FILE_SHARE_WRITE)
                    .custom_flags(FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT)
                    .open(parent);
                let Ok(file) = handle else {
                    return File::options().write(true).create_new(true).open(path);
                };
                &self.active.insert((parent.to_owned(), file)).1
            }
        };
        self.wide.clear();
        self.wide.extend(leaf.encode_wide());
        if self.wide.iter().any(|c| matches!(c, 0 | 47 | 58 | 92)) {
            return Err(io::ErrorKind::InvalidInput.into());
        }
        let len = u16::try_from(std::mem::size_of_val(self.wide.as_slice()))
            .map_err(|_| io::ErrorKind::InvalidInput)?;
        let name = UNICODE_STRING {
            Length: len,
            MaximumLength: len,
            Buffer: self.wide.as_mut_ptr(),
        };
        let attrs = OBJECT_ATTRIBUTES {
            Length: size_of::<OBJECT_ATTRIBUTES>() as u32,
            ObjectName: &name,
            RootDirectory: folder.as_raw_handle(),
            Attributes: OBJ_CASE_INSENSITIVE,
            ..Default::default()
        };
        let mut handle = ptr::null_mut();
        let mut status = IO_STATUS_BLOCK::default();
        // Имя и папка живут до возврата синхронного вызова. FILE_CREATE
        // исключает открытие существующего объекта даже при гонке имён.
        let result = unsafe {
            NtCreateFile(
                &mut handle,
                FILE_GENERIC_WRITE,
                &attrs,
                &mut status,
                ptr::null(),
                FILE_ATTRIBUTE_NORMAL,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                FILE_CREATE,
                FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE | FILE_OPEN_REPARSE_POINT,
                ptr::null(),
                0,
            )
        };
        if result < 0 {
            // Преобразование NTSTATUS не обращается к пользовательским указателям.
            return Err(io::Error::from_raw_os_error(
                unsafe { RtlNtStatusToDosError(result) } as i32,
            ));
        }
        // При успехе единственный владелец нового дескриптора — File.
        Ok(unsafe { File::from_raw_handle(handle) })
    }
}
