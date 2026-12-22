//! Изолирует ABI LZMA SDK от контейнеров. Состояние декодера освобождается
//! при выходе по ошибке, отмене и нормальном завершении чтения.
use std::{
    ffi::c_void,
    io::{self, BufRead, Read},
    ptr::NonNull,
};

unsafe extern "C" {
    fn zyl_sdk_new(second: i32, props: *const u8) -> *mut c_void;
    fn zyl_sdk_free(d: *mut c_void);
    fn zyl_sdk_step(
        d: *mut c_void,
        src: *const u8,
        n: *mut usize,
        dst: *mut u8,
        out: *mut usize,
        last: i32,
    ) -> i32;
    fn zyl_sdk_pack(
        second: i32,
        level: u32,
        dict: u32,
        src: *const u8,
        n: usize,
        dst: *mut u8,
        out: *mut usize,
    ) -> i32;
}

/// Сжимает до 4 МиБ. Возвращает поток с маркером конца либо ошибку SDK.
pub(super) fn encode(data: &[u8], level: u32, dict: u32, second: bool) -> io::Result<Vec<u8>> {
    crate::checkpoint()?;
    let mut len = data.len() + data.len() / 3 + 4096;
    let mut bytes = vec![0; len];
    // SAFETY: C получает длины обоих срезов и не сохраняет их адреса.
    let code = unsafe {
        zyl_sdk_pack(
            second.into(),
            level.min(9),
            dict,
            data.as_ptr(),
            data.len(),
            bytes.as_mut_ptr(),
            &mut len,
        )
    };
    if code != 0 {
        return Err(io::Error::other(format!("LZMA SDK encode {code}")));
    }
    bytes.truncate(len);
    Ok(bytes)
}

struct Handle(NonNull<c_void>);
impl Drop for Handle {
    fn drop(&mut self) {
        // SAFETY: единственный владелец указателя, выделенного zyl_sdk_new.
        unsafe { zyl_sdk_free(self.0.as_ptr()) }
    }
}
// SAFETY: словарь и состояние принадлежат одному экземпляру без привязки к потоку.
unsafe impl Send for Handle {}

/// Сохраняет непрочитанный хвост во внешнем буфере XZ. Указатель на метод
/// позволяет сохранить общий интерфейс Read для остальных реализаций.
pub(super) struct Decoder<R> {
    handle: Handle,
    input: R,
    consumed: usize,
    remaining: Option<u64>,
    done: bool,
    step: fn(&mut Self, &mut [u8]) -> io::Result<usize>,
}
impl<R> Decoder<R> {
    pub(super) fn into_parts(self) -> (R, usize) {
        (self.input, self.consumed)
    }
}
impl<R: BufRead> Decoder<R> {
    /// Создаёт декодер по проверенным свойствам. None означает поток с маркером.
    pub(super) fn new(
        input: R,
        props: [u8; 5],
        second: bool,
        remaining: Option<u64>,
    ) -> io::Result<Self> {
        // SAFETY: SDK копирует свойства при создании, принимает один или пять байтов.
        let ptr = unsafe { zyl_sdk_new(second.into(), props.as_ptr()) };
        let handle = Handle(NonNull::new(ptr).ok_or(io::ErrorKind::OutOfMemory)?);
        Ok(Self {
            input,
            handle,
            consumed: 0,
            remaining,
            done: false,
            step: Self::decode,
        })
    }
    fn decode(&mut self, b: &mut [u8]) -> io::Result<usize> {
        while !self.done && !b.is_empty() {
            crate::checkpoint()?;
            let src = self.input.fill_buf()?;
            let mut n = src.len();
            let mut out = b.len().min(128 << 10);
            if let Some(left) = self.remaining {
                out = left.min(out as u64) as usize;
            }
            let last = self.remaining == Some(out as u64);
            // SAFETY: буферы раздельные, длины ограничены срезами. Доступ к состоянию исключительный.
            let result = unsafe {
                zyl_sdk_step(
                    self.handle.0.as_ptr(),
                    src.as_ptr(),
                    &mut n,
                    b.as_mut_ptr(),
                    &mut out,
                    last.into(),
                )
            };
            if result < 0 {
                return Err(io::Error::new(
                    io::ErrorKind::InvalidData,
                    format!("LZMA SDK decode {result}"),
                ));
            }
            self.input.consume(n);
            self.consumed = self
                .consumed
                .checked_add(n)
                .ok_or(io::ErrorKind::InvalidData)?;
            self.done = result == 1;
            if let Some(left) = &mut self.remaining {
                *left -= out as u64;
                if self.done && *left != 0 {
                    return Err(io::ErrorKind::UnexpectedEof.into());
                }
            }
            if out != 0 {
                return Ok(out);
            }
            if n == 0 && !self.done {
                return Err(io::ErrorKind::UnexpectedEof.into());
            }
        }
        Ok(0)
    }
}
impl<R> Read for Decoder<R> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        (self.step)(self, b)
    }
}
