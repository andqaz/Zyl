//! Адаптер обработчиков сложных образов из загрузчика Windows.
//! Владелец выходного канала — рабочий поток. Закрытие чтения останавливает запись.
use anyhow::{Context, Result, ensure};
use std::{
    io::{self, Read},
    os::windows::{ffi::OsStrExt, io::AsRawHandle},
    path::Path,
};
use windows_sys::Win32::{
    Foundation::HANDLE,
    System::LibraryLoader::{GetModuleHandleW, GetProcAddress},
};

/// Получает каталог или содержимое одной записи из текущего процесса Zyl.
pub(crate) fn decode<T>(
    src: &Path,
    key: Option<&str>,
    password: Option<&[u8]>,
    read: impl FnOnce(&mut dyn Read) -> Result<T>,
) -> Result<T> {
    ensure!(password.is_none(), "image passwords are unsupported");
    let source: Vec<u16> = src
        .canonicalize()?
        .as_os_str()
        .encode_wide()
        .chain([0])
        .collect();
    ensure!(key.is_none_or(|s| !s.contains('\0')));
    let member = key.map(|s| s.encode_utf16().chain([0]).collect::<Vec<_>>());
    type Decoder = unsafe extern "C" fn(*const u16, *const u16, HANDLE) -> i32;
    // SAFETY: символ экспортируется только загрузчиком Zyl, ABI определён в DiskImage.cpp.
    let decoder: Decoder = unsafe {
        let module = GetModuleHandleW(std::ptr::null());
        ensure!(!module.is_null());
        let address = GetProcAddress(module, c"ZylImage".as_ptr().cast())
            .context("image codec requires the Zyl Windows launcher")?;
        std::mem::transmute(address)
    };
    let (mut input, output) = io::pipe()?;
    let worker = std::thread::Builder::new().spawn(move || {
        let key = member.as_ref().map_or(std::ptr::null(), |s| s.as_ptr());
        // SAFETY: пути и дескриптор принадлежат потоку до возврата декодера.
        unsafe { decoder(source.as_ptr(), key, output.as_raw_handle()) }
    })?;
    let value = read(&mut input);
    drop(input);
    let status = worker
        .join()
        .map_err(|_| io::Error::other("image worker failed"))?;
    let value = value?;
    ensure!(status == 1, "unsupported or damaged image");
    Ok(value)
}
