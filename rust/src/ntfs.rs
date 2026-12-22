//! Сохранение дескриптора NTFS в текстовом виде и именованных потоков ZYL.
//! Восстановление DACL разрешено только при явном запросе нативных свойств.
use anyhow::{Context, Result, ensure};
use byteorder::{ByteOrder, LittleEndian as Le, WriteBytesExt};
use std::{
    fs::File,
    io::{self, Read, Write},
    os::windows::{fs::OpenOptionsExt, io::AsRawHandle},
    path::{Path, PathBuf},
    ptr::null_mut,
};
use windows_sys::Win32::{
    Foundation::*,
    Security::{Authorization::*, *},
    Storage::FileSystem::*,
};
/// Восстанавливает только пользовательские атрибуты. Нулевые даты сохраняют уже заданное время.
pub(crate) fn set_attributes(file: &File, flags: u32) -> Result<()> {
    let mask = FILE_ATTRIBUTE_ARCHIVE
        | FILE_ATTRIBUTE_HIDDEN
        | FILE_ATTRIBUTE_READONLY
        | FILE_ATTRIBUTE_SYSTEM
        | FILE_ATTRIBUTE_NOT_CONTENT_INDEXED;
    let info = FILE_BASIC_INFO {
        FileAttributes: if flags & mask == 0 {
            FILE_ATTRIBUTE_NORMAL
        } else {
            flags & mask
        },
        ..Default::default()
    };
    // SAFETY: размер и тип соответствуют FileBasicInfo, файл открыт с FILE_WRITE_ATTRIBUTES.
    if unsafe {
        SetFileInformationByHandle(
            file.as_raw_handle(),
            FileBasicInfo,
            (&raw const info).cast(),
            std::mem::size_of_val(&info) as u32,
        )
    } == 0
    {
        return Err(io::Error::last_os_error().into());
    }
    Ok(())
}
const MAX: usize = 16 << 20;
const INFO: u32 =
    OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;
fn stream(path: &Path, name: &str) -> Result<PathBuf> {
    ensure!(
        !name.is_empty() && !name.contains(['/', '\\', ':', '\0']) && !matches!(name, "." | "..")
    );
    let mut p = path.as_os_str().to_owned();
    p.push(":");
    p.push(name);
    Ok(p.into())
}
fn append(out: &mut Vec<u8>, key: &str, value: &[u8]) -> Result<()> {
    ensure!(value.len() <= MAX && out.len() + key.len() + value.len() + 6 <= MAX);
    out.write_u16::<Le>(key.len().try_into()?)?;
    out.write_u32::<Le>(value.len() as u32)?;
    out.extend(key.as_bytes());
    out.extend(value);
    Ok(())
}
fn streams(f: &File, path: &Path, out: &mut Vec<u8>) -> Result<()> {
    let mut buf = vec![0u64; 64];
    loop {
        // Буфер выровнен по u64 и остаётся жив до завершения чтения таблицы.
        if unsafe {
            GetFileInformationByHandleEx(
                f.as_raw_handle(),
                FileStreamInfo,
                buf.as_mut_ptr().cast(),
                (buf.len() * 8) as u32,
            )
        } != 0
        {
            break;
        }
        let err = io::Error::last_os_error();
        match err.raw_os_error().unwrap_or_default() as u32 {
            ERROR_HANDLE_EOF | ERROR_NOT_SUPPORTED | ERROR_INVALID_PARAMETER => return Ok(()),
            ERROR_MORE_DATA | ERROR_INSUFFICIENT_BUFFER if buf.len() < 131072 => {
                buf.resize(buf.len() * 2, 0)
            }
            _ => return Err(err.into()),
        }
    }
    // Представление целочисленного буфера в виде байтов не меняет выравнивание.
    let mut bytes = unsafe { std::slice::from_raw_parts(buf.as_ptr().cast::<u8>(), buf.len() * 8) };
    let mut seen = 0;
    loop {
        ensure!(bytes.len() >= 24);
        let next = Le::read_u32(bytes) as usize;
        let n = Le::read_u32(&bytes[4..]) as usize;
        let size = Le::read_u64(&bytes[8..]);
        ensure!(n > 0 && n.is_multiple_of(2) && n <= bytes.len() - 24);
        if n != 14 || bytes[24..38] != *b":\0:\0$\0D\0A\0T\0A\0" {
            let wide: Vec<_> = bytes[24..24 + n]
                .as_chunks::<2>()
                .0
                .iter()
                .map(|v| u16::from_le_bytes(*v))
                .collect();
            let raw = String::from_utf16(&wide)?;
            if let Some(name) = raw.strip_prefix(':').and_then(|s| s.strip_suffix(":$DATA")) {
                seen += 1;
                ensure!(seen < 4096 && size <= MAX as u64 && out.len() + size as usize <= MAX);
                let mut value = vec![];
                File::open(stream(path, name)?)?
                    .take(size + 1)
                    .read_to_end(&mut value)?;
                ensure!(value.len() as u64 == size, "stream changed");
                append(out, &format!("ADS:{name}"), &value)?;
            }
        }
        if next == 0 {
            break;
        }
        ensure!(next >= 24 + n && next <= bytes.len());
        bytes = &bytes[next..]
    }
    Ok(())
}
#[derive(Default)]
pub(crate) struct Cache {
    descriptor: Vec<u32>,
    text: String,
}
impl Cache {
    pub(crate) fn capture(&mut self, path: &Path, opened: Option<&File>) -> Result<Vec<u8>> {
        let dir;
        let f = if let Some(f) = opened {
            f
        } else {
            dir = File::options()
                .read(true)
                .custom_flags(FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT)
                .open(path)?;
            &dir
        };
        let mut attrs = vec![];
        streams(f, path, &mut attrs)?;
        let mut data = vec![0u32; 256];
        let mut size = 0;
        loop {
            // При недостаточной ёмкости Windows сообщает размер в байтах.
            if unsafe {
                GetKernelObjectSecurity(
                    f.as_raw_handle(),
                    INFO,
                    data.as_mut_ptr().cast(),
                    (data.len() * 4) as u32,
                    &mut size,
                )
            } != 0
            {
                break;
            }
            let err = io::Error::last_os_error();
            match err.raw_os_error().unwrap_or_default() as u32 {
                ERROR_INSUFFICIENT_BUFFER
                    if size <= MAX as u32 && size as usize > data.len() * 4 =>
                {
                    data.resize(size.div_ceil(4) as usize, 0)
                }
                ERROR_NOT_SUPPORTED | ERROR_INVALID_FUNCTION => return Ok(attrs),
                _ => return Err(err.into()),
            }
        }
        ensure!(size > 0 && size as usize <= data.len() * 4);
        data.truncate(size.div_ceil(4) as usize);
        if self.descriptor != data {
            let mut ptr = null_mut();
            let mut len = 0;
            // Строку выделяет Win32. Копируем до освобождения LocalFree.
            let text = unsafe {
                if ConvertSecurityDescriptorToStringSecurityDescriptorW(
                    data.as_mut_ptr().cast(),
                    SDDL_REVISION_1,
                    INFO,
                    &mut ptr,
                    &mut len,
                ) == 0
                {
                    return Err(io::Error::last_os_error().into());
                }
                let owned = String::from_utf16(std::slice::from_raw_parts(ptr, len as usize));
                LocalFree(ptr.cast());
                owned?
            };
            self.text = text.trim_end_matches('\0').to_owned();
            self.descriptor = data;
        }
        append(&mut attrs, "SDDL", self.text.as_bytes())?;
        Ok(attrs)
    }
}
pub(crate) fn apply(f: &File, path: &Path, key: &[u8], value: &[u8]) -> Result<()> {
    if key != b"SDDL" {
        let name = std::str::from_utf8(key)?
            .strip_prefix("ADS:")
            .context("unknown NTFS field")?;
        File::create_new(stream(path, name)?)?.write_all(value)?;
        return Ok(());
    }
    ensure!(!value.contains(&0));
    let text: Vec<_> = std::str::from_utf8(value)?
        .encode_utf16()
        .chain([0])
        .collect();
    // Двоичные смещения дескрипторов из архива не используются. Разбор
    // выполняет Windows. Дескриптор жив до окончания restore_security.
    unsafe {
        let mut sd = null_mut();
        if ConvertStringSecurityDescriptorToSecurityDescriptorW(
            text.as_ptr(),
            SDDL_REVISION_1,
            &mut sd,
            null_mut(),
        ) == 0
        {
            return Err(io::Error::last_os_error().into());
        }
        let result = restore_security(f, sd);
        LocalFree(sd);
        result?;
    }
    Ok(())
}

/// Сравнивает SID с текущими, чтобы не запрашивать WRITE_OWNER без необходимости.
/// При недостатке прав восстановление прерывается до публикации дерева.
unsafe fn restore_security(file: &File, sd: PSECURITY_DESCRIPTOR) -> io::Result<()> {
    let handle = file.as_raw_handle();
    let (mut present, mut defaulted, mut control, mut revision) = (0, 0, 0, 0);
    let (mut acl, mut owner, mut group) = (null_mut(), null_mut(), null_mut());
    // SAFETY: все выходные указатели принадлежат этому вызову, SID и ACL
    // заимствованы из разобранного Windows дескриптора до его освобождения.
    unsafe {
        if GetSecurityDescriptorDacl(sd, &mut present, &mut acl, &mut defaulted) == 0
            || GetSecurityDescriptorOwner(sd, &mut owner, &mut defaulted) == 0
            || GetSecurityDescriptorGroup(sd, &mut group, &mut defaulted) == 0
            || GetSecurityDescriptorControl(sd, &mut control, &mut revision) == 0
        {
            return Err(io::Error::last_os_error());
        }
        if present == 0 || acl.is_null() || owner.is_null() || group.is_null() {
            return Err(io::Error::other("incomplete NTFS security descriptor"));
        }
        let (mut current, mut user, mut primary) = (null_mut(), null_mut(), null_mut());
        let status = GetSecurityInfo(
            handle,
            SE_FILE_OBJECT,
            OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION,
            &mut user,
            &mut primary,
            null_mut(),
            null_mut(),
            &mut current,
        );
        if status != ERROR_SUCCESS {
            return Err(io::Error::from_raw_os_error(status as i32));
        }
        if !user.is_null() && EqualSid(user, owner) != 0 {
            owner = null_mut()
        }
        if !primary.is_null() && EqualSid(primary, group) != 0 {
            group = null_mut()
        }
        LocalFree(current);
        // Установка наследуемой DACL через SetSecurityInfo на каталоге
        // повторно меняет ACL и ARCHIVE уже восстановленных дочерних файлов.
        // Для обычного дескриптора достаточно записи только текущего объекта.
        if owner.is_null() && group.is_null() && control & SE_DACL_PROTECTED == 0 {
            if SetKernelObjectSecurity(handle, DACL_SECURITY_INFORMATION, sd) == 0 {
                return Err(io::Error::last_os_error());
            }
            return Ok(());
        }
        let mut flags = DACL_SECURITY_INFORMATION;
        if control & SE_DACL_PROTECTED != 0 {
            flags |= PROTECTED_DACL_SECURITY_INFORMATION
        }
        if !owner.is_null() {
            flags |= OWNER_SECURITY_INFORMATION
        }
        if !group.is_null() {
            flags |= GROUP_SECURITY_INFORMATION
        }
        let reopened;
        let target = if !owner.is_null() || !group.is_null() {
            use std::os::windows::io::FromRawHandle;
            let h = ReOpenFile(
                handle,
                WRITE_DAC | WRITE_OWNER,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
            );
            if h == INVALID_HANDLE_VALUE {
                return Err(io::Error::last_os_error());
            }
            reopened = File::from_raw_handle(h);
            reopened.as_raw_handle()
        } else {
            handle
        };
        let status = SetSecurityInfo(target, SE_FILE_OBJECT, flags, owner, group, acl, null_mut());
        if status != ERROR_SUCCESS {
            return Err(io::Error::from_raw_os_error(status as i32));
        }
    }
    Ok(())
}
