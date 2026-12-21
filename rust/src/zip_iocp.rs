//! Порт завершения записи проверенных файлов ZIP одной группы Windows.
//! Владеет буферами до получения уведомления ядра. Завершает все записи
//! до публикации рабочего каталога или его удаления при отмене.
use crate::member_meta::MemberMeta;
use std::{
    fs::File,
    io,
    os::windows::io::{AsRawHandle, FromRawHandle, OwnedHandle},
    ptr,
};
use windows_sys::Win32::{
    Foundation::{ERROR_IO_PENDING, INVALID_HANDLE_VALUE},
    Storage::FileSystem::WriteFile,
    System::IO::{
        CreateIoCompletionPort, GetOverlappedResult, GetQueuedCompletionStatus, OVERLAPPED,
    },
};

const DEPTH: usize = 4;

// OVERLAPPED находится по адресу всей заявки. После передачи в WriteFile
// его адрес не меняется вплоть до извлечения пакета из порта.
#[repr(C)]
struct Request {
    state: OVERLAPPED,
    file: File,
    bytes: Vec<u8>,
    meta: MemberMeta,
}

/// Один работник читает только свой порт, чужие пакеты в него не поступают.
pub(crate) struct Writes {
    port: OwnedHandle,
    pending: Vec<*mut Request>,
}

impl Writes {
    /// Создаёт частный порт до открытия файлов. При нехватке ресурсов
    /// вызывающий код может использовать обычную синхронную запись.
    pub(crate) fn new() -> io::Result<Self> {
        // INVALID_HANDLE_VALUE создаёт новый порт без привязки к файлу.
        let port = unsafe { CreateIoCompletionPort(INVALID_HANDLE_VALUE, ptr::null_mut(), 0, 1) };
        if port.is_null() {
            return Err(io::Error::last_os_error());
        }
        Ok(Self {
            // Успешный вызов возвращает новый дескриптор в нашу собственность.
            port: unsafe { OwnedHandle::from_raw_handle(port) },
            pending: Vec::with_capacity(DEPTH),
        })
    }

    /// Передаёт буфер записи и возвращает освободившийся буфер в data.
    /// Дескриптор должен быть открыт для перекрывающегося ввода-вывода.
    pub(crate) fn submit(
        &mut self,
        file: File,
        data: &mut Vec<u8>,
        meta: MemberMeta,
    ) -> io::Result<()> {
        let size = u32::try_from(data.len()).map_err(|_| io::ErrorKind::InvalidInput)?;
        let handle = file.as_raw_handle();
        // Файл новый, ещё не связан с портом. Оба дескриптора живы.
        if unsafe { CreateIoCompletionPort(handle, self.port.as_raw_handle(), 0, 0) }.is_null() {
            return Err(io::Error::last_os_error());
        }
        let request = Box::into_raw(Box::new(Request {
            state: OVERLAPPED::default(),
            file,
            bytes: std::mem::take(data),
            meta,
        }));
        // Буфер и OVERLAPPED принадлежат заявке. Даже немедленный успех
        // ставит пакет в очередь, режим пропуска уведомлений не включён.
        if unsafe {
            WriteFile(
                handle,
                (*request).bytes.as_ptr(),
                size,
                ptr::null_mut(),
                request.cast(),
            )
        } == 0
        {
            let error = io::Error::last_os_error();
            if error.raw_os_error() != Some(ERROR_IO_PENDING as i32) {
                // Запрос отклонён синхронно, завершения не будет.
                drop(unsafe { Box::from_raw(request) });
                return Err(error);
            }
        }
        self.pending.push(request);
        if self.pending.len() == DEPTH {
            *data = self.complete()?;
        }
        Ok(())
    }

    fn complete(&mut self) -> io::Result<Vec<u8>> {
        let mut state = ptr::null_mut();
        let mut written = 0;
        let mut key = 0;
        // Единственный потребитель, ждём до завершения без таймаута.
        let ok = unsafe {
            GetQueuedCompletionStatus(
                self.port.as_raw_handle(),
                &mut written,
                &mut key,
                &mut state,
                u32::MAX,
            )
        };
        if state.is_null() {
            let error = io::Error::last_os_error();
            // При отказе порта ждём каждый файл отдельно. У каждого
            // дескриптора только одна операция, других владельцев нет.
            for request in self.pending.drain(..) {
                unsafe {
                    GetOverlappedResult(
                        (*request).file.as_raw_handle(),
                        request.cast(),
                        &mut written,
                        1,
                    );
                    drop(Box::from_raw(request));
                }
            }
            return Err(error);
        }
        let index = self
            .pending
            .iter()
            .position(|&p| p == state.cast())
            .expect("foreign IOCP packet");
        let request = self.pending.swap_remove(index);
        // Пакет извлекается один раз и завершает владение буфером со стороны ОС.
        let job = unsafe { Box::from_raw(request) };
        if ok == 0 {
            return Err(io::Error::last_os_error());
        }
        if written as usize != job.bytes.len() {
            return Err(io::ErrorKind::WriteZero.into());
        }
        job.meta.stamp(&job.file)?;
        Ok(job.bytes)
    }

    /// Возвращает первую ошибку после освобождения всех завершённых запросов.
    pub(crate) fn finish(&mut self) -> io::Result<()> {
        let mut result = Ok(());
        while !self.pending.is_empty() {
            if let Err(e) = self.complete()
                && result.is_ok()
            {
                result = Err(e);
            }
        }
        result
    }
}

impl Drop for Writes {
    fn drop(&mut self) {
        // При отмене или панике исходная ошибка имеет приоритет.
        let _ = self.finish();
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::output::platform::Directory;

    #[test]
    fn reused_buffers_and_early_exit() -> io::Result<()> {
        let root = tempfile::tempdir()?;
        let mut directory = Directory::default();
        for abort in [false, true] {
            let count = 3 * DEPTH + 1;
            let name = |n| root.path().join(format!("проверка-{abort}-{n}.bin"));
            {
                let mut port = Writes::new()?;
                let mut data = Vec::new();
                for n in 0..count {
                    data.clear();
                    data.resize(4096 * n + 1, n as u8);
                    let file = directory.create_overlapped(&name(n), data.len() as u64)?;
                    port.submit(file, &mut data, MemberMeta::default())?;
                }
                if !abort {
                    port.finish()?;
                }
            }
            for n in 0..count {
                assert_eq!(std::fs::read(name(n))?, vec![n as u8; 4096 * n + 1]);
                assert!(directory.create_overlapped(&name(n), 1).is_err());
            }
        }
        Ok(())
    }
}
