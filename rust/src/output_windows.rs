//! Создание обычных файлов NTFS относительно открытой папки.
//! Общий дескриптор каталога доступен только для обхода внутри рабочего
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
    sync::{Arc, OnceLock},
};
use windows_sys::{
    Wdk::{
        Foundation::OBJECT_ATTRIBUTES,
        Storage::FileSystem::{
            FILE_CREATE, FILE_NON_DIRECTORY_FILE, FILE_OPEN_REPARSE_POINT, FILE_SEQUENTIAL_ONLY,
            FILE_SYNCHRONOUS_IO_NONALERT, NtCreateFile,
        },
    },
    Win32::{
        Foundation::{OBJ_CASE_INSENSITIVE, RtlNtStatusToDosError, UNICODE_STRING},
        Storage::FileSystem::{
            FILE_ATTRIBUTE_NORMAL, FILE_FLAG_BACKUP_SEMANTICS, FILE_FLAG_OPEN_REPARSE_POINT,
            FILE_GENERIC_WRITE, FILE_READ_ATTRIBUTES, FILE_SHARE_READ, FILE_SHARE_WRITE,
            FILE_TRAVERSE, FILE_WRITE_ATTRIBUTES, FILE_WRITE_DATA, SYNCHRONIZE,
        },
        System::IO::IO_STATUS_BLOCK,
    },
};

/// Один открытый каталог на соседние порции ZIP. После закрытия очереди
/// дескриптор освобождается до создания ссылок и публикации результата.
pub(crate) type SharedParent = Arc<OnceLock<(PathBuf, File)>>;

#[derive(Default)]
pub(crate) struct Directory {
    pub(crate) shared: Option<SharedParent>,
    active: Option<(PathBuf, File)>,
    wide: Vec<u16>,
}

impl Directory {
    /// При создании короткого файла передаёт NTFS подсказку для выделения места.
    /// Размер файла меняется только при записи. Для больших и пустых записей
    /// оставляем обычное поведение, не резервируя место по данным из заголовка.
    pub(crate) fn create_sized(&mut self, path: &Path, size: u64) -> io::Result<File> {
        self.create_mode(path, size, false, 128 << 10)
    }

    /// Создаёт новый файл для IOCP относительно того же открытого каталога.
    pub(crate) fn create_overlapped(&mut self, path: &Path, size: u64) -> io::Result<File> {
        self.create_mode(path, size, true, 128 << 10)
    }

    /// Резервирует место только для готового проверенного буфера.
    /// Потоковые записи по-прежнему не доверяют размеру из заголовка.
    pub(crate) fn create_buffered(&mut self, path: &Path, size: u64) -> io::Result<File> {
        self.create_mode(path, size, false, 8 << 20)
    }

    fn create_mode(
        &mut self,
        path: &Path,
        size: u64,
        overlapped: bool,
        sequential_limit: u64,
    ) -> io::Result<File> {
        let parent = path.parent().ok_or(io::ErrorKind::InvalidInput)?;
        let leaf = path.file_name().ok_or(io::ErrorKind::InvalidInput)?;
        let cached = self.shared.as_ref().and_then(|slot| slot.get());
        let folder = match cached.or(self.active.as_ref()) {
            Some((dir, file)) if dir.as_os_str() == parent.as_os_str() => file,
            _ => {
                let handle = File::options()
                    .access_mode(FILE_TRAVERSE)
                    .share_mode(FILE_SHARE_READ | FILE_SHARE_WRITE)
                    .custom_flags(FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT)
                    .open(parent);
                let file = match handle {
                    Ok(file) => file,
                    Err(error) if error.kind() == io::ErrorKind::NotFound => return Err(error),
                    Err(_) => {
                        let mut options = File::options();
                        if overlapped {
                            options.custom_flags(
                                windows_sys::Win32::Storage::FileSystem::FILE_FLAG_OVERLAPPED,
                            );
                        }
                        return options.write(true).create_new(true).open(path);
                    }
                };
                if let Some(slot) = &self.shared {
                    // Работники могут открыть папку одновременно. Первый сохраняет
                    // дескриптор, остальные закрывают собственные копии.
                    let (dir, handle) = slot.get_or_init(|| (parent.to_owned(), file));
                    if dir.as_os_str() != parent.as_os_str() {
                        return Err(io::ErrorKind::InvalidInput.into());
                    }
                    handle
                } else {
                    &self.active.insert((parent.to_owned(), file)).1
                }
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
        let allocation = size as i64;
        // Для коротких записей NTFS достаточно одной записи данных.
        let hint = if (32769..=sequential_limit).contains(&size) {
            &allocation as *const i64
        } else {
            ptr::null()
        };
        let mut handle = ptr::null_mut();
        let mut status = IO_STATUS_BLOCK::default();
        // При последовательной записи достаточно данных, временных меток и
        // чтения атрибутов для восстановления режима «только чтение».
        let (sync, access) = if overlapped {
            (0, FILE_GENERIC_WRITE)
        } else {
            // Короткая запись поступает целиком без позиционных операций.
            // Разреженные и перекрывающиеся записи не меняют режим кеша.
            let sequential = if (1..=sequential_limit).contains(&size) {
                FILE_SEQUENTIAL_ONLY
            } else {
                0
            };
            (
                FILE_SYNCHRONOUS_IO_NONALERT | sequential,
                FILE_WRITE_DATA | FILE_WRITE_ATTRIBUTES | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
            )
        };
        // Имя и папка живут до возврата вызова создания. FILE_CREATE
        // исключает открытие существующего объекта даже при гонке имён.
        let mut create = |hint| unsafe {
            NtCreateFile(
                &mut handle,
                access,
                &attrs,
                &mut status,
                hint,
                FILE_ATTRIBUTE_NORMAL,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                FILE_CREATE,
                sync | FILE_NON_DIRECTORY_FILE | FILE_OPEN_REPARSE_POINT,
                ptr::null(),
                0,
            )
        };
        let mut result = create(hint);
        // Некоторые драйверы не поддерживают резервирование при создании.
        // Повтор с тем же FILE_CREATE никогда не откроет существующий файл.
        if !hint.is_null()
            && matches!(
                result,
                windows_sys::Win32::Foundation::STATUS_INVALID_PARAMETER
                    | windows_sys::Win32::Foundation::STATUS_NOT_SUPPORTED
            )
        {
            result = create(ptr::null());
        }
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
