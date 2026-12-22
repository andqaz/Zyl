//! Мост к локальным обработчикам дополнительных файловых систем.
//! Входной путь принадлежит приложению. Данные выдаются в канал,
//! имена и фактический объём контролирует общий получатель Rust.
#[cfg(target_os = "macos")]
use anyhow::Context;
use anyhow::{Result, ensure};
use std::{
    ffi::CString,
    io::{self, Read},
    os::fd::AsRawFd,
    path::Path,
};

struct Library(*mut libc::c_void);
impl Drop for Library {
    fn drop(&mut self) {
        // SAFETY: библиотека открывается один раз внутри потока чтения.
        unsafe {
            libc::dlclose(self.0);
        }
    }
}

/// Запрашивает каталог либо один файл без запуска внешнего процесса.
/// Библиотека берётся только из поставки рядом с исполняемым файлом.
pub(crate) fn decode<T>(
    src: &Path,
    key: Option<&str>,
    password: Option<&[u8]>,
    read: impl FnOnce(&mut dyn Read) -> Result<T>,
) -> Result<T> {
    ensure!(password.is_none(), "image passwords are unsupported");
    let exe = std::env::current_exe()?;
    #[cfg(target_os = "macos")]
    let library = {
        let folder = exe.parent().context("missing executable directory")?;
        if folder.ends_with("Contents/MacOS") {
            folder.join("../PlugIns/ZylPreview.appex/Contents/Frameworks/libZylCatalog.dylib")
        } else {
            folder.join("libZylCatalog.dylib")
        }
    };
    #[cfg(target_os = "linux")]
    let library = exe.with_file_name("libZylImages.so");
    let library = CString::new(library.as_os_str().as_encoded_bytes())?;
    let source = CString::new(src.canonicalize()?.as_os_str().as_encoded_bytes())?;
    let member = key.map(CString::new).transpose()?;
    let (mut input, output) = io::pipe()?;
    let worker = std::thread::Builder::new().spawn(move || -> Result<()> {
        type Decoder = unsafe extern "C" fn(
            *const libc::c_char,
            *const libc::c_char,
            libc::c_int,
        ) -> libc::c_int;
        // SAFETY: путь абсолютный, дескриптор и строки действительны до
        // возврата ZylImage. Символ не используется после dlclose.
        unsafe {
            let handle = libc::dlopen(library.as_ptr(), libc::RTLD_NOW | libc::RTLD_LOCAL);
            ensure!(!handle.is_null(), "cannot load packaged image codec");
            let lib = Library(handle);
            let symbol = libc::dlsym(lib.0, c"ZylImage".as_ptr());
            ensure!(!symbol.is_null(), "missing image codec entry point");
            let decoder: Decoder = std::mem::transmute(symbol);
            let name = member.as_ref().map_or(std::ptr::null(), |s| s.as_ptr());
            ensure!(
                decoder(source.as_ptr(), name, output.as_raw_fd()) == 1,
                "unsupported or damaged image"
            );
        }
        Ok(())
    })?;
    let value = read(&mut input);
    drop(input);
    let status = worker
        .join()
        .map_err(|_| io::Error::other("image worker failed"))?;
    let value = value?;
    status?;
    Ok(value)
}
