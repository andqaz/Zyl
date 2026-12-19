//! Восстановление доступных свойств после верификации ZYL. Обычная распаковка
//! не требует привилегий, режим восстановления выбирает вызывающая сторона.
use anyhow::{Context, Result, ensure};
use byteorder::{ByteOrder, LittleEndian as Le};
use std::{
    fs::File,
    path::Path,
    time::{Duration, SystemTime, UNIX_EPOCH},
};

pub(crate) const SYSTEM: u8 = if cfg!(windows) {
    3
} else if cfg!(target_os = "macos") {
    2
} else {
    1
};
#[derive(Default)]
pub(crate) struct Restore {
    enabled: bool,
    native: bool,
    bytes: usize,
    items: Vec<(String, u16, SystemTime, Vec<u8>)>,
}
impl Restore {
    pub(crate) fn new(native: bool) -> Self {
        Self {
            enabled: true,
            native,
            ..Self::default()
        }
    }
    pub(crate) fn save(
        &mut self,
        path: &str,
        mode: u16,
        time: SystemTime,
        b: Vec<u8>,
    ) -> Result<()> {
        if !self.enabled {
            return Ok(());
        }
        ensure!(b.len() >= 41, "archive does not contain snapshot metadata");
        ensure!(
            !self.native || b[0] == SYSTEM,
            "metadata belongs to another system"
        );
        self.bytes += b.len() + path.len() + 64;
        ensure!(self.bytes <= crate::index::LIMIT, "metadata restore limit");
        self.items.push((path.into(), mode, time, b));
        Ok(())
    }
    pub(crate) fn finish(self, root: &Path) -> Result<()> {
        for (path, mode, modified, b) in self.items.into_iter().rev() {
            let path = root.join(path);
            let mut opts = File::options();
            opts.read(true);
            #[cfg(unix)]
            {
                use std::os::unix::fs::OpenOptionsExt;
                opts.custom_flags(libc::O_NOFOLLOW | libc::O_NONBLOCK);
            }
            #[cfg(windows)]
            {
                use std::os::windows::fs::OpenOptionsExt;
                use windows_sys::Win32::Storage::FileSystem::*;
                opts.access_mode(
                    FILE_WRITE_ATTRIBUTES
                        | FILE_READ_ATTRIBUTES
                        | if self.native {
                            WRITE_DAC | READ_CONTROL
                        } else {
                            0
                        },
                )
                .custom_flags(FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT);
            }
            let file = opts.open(&path)?;
            let m = file.metadata()?;
            ensure!(m.is_file() || m.is_dir());
            let times = std::fs::FileTimes::new()
                .set_accessed(stamp(&b[13..])?)
                .set_modified(modified);
            #[cfg(windows)]
            {
                use std::os::windows::fs::FileTimesExt;
                if self.native {
                    file.set_times(times.set_created(stamp(&b[25..])?))?;
                }
            }
            #[cfg(target_os = "macos")]
            {
                use std::os::macos::fs::FileTimesExt;
                if self.native {
                    file.set_times(times.set_created(stamp(&b[25..])?))?;
                }
            }
            file.set_times(times)?;
            let offset = 41 + 16 * (Le::read_u32(&b[37..]) as usize).saturating_sub(1);
            #[cfg(unix)]
            {
                use std::os::unix::fs::{MetadataExt, PermissionsExt, fchown};
                if self.native {
                    let uid = Le::read_u32(&b[1..]);
                    let gid = Le::read_u32(&b[5..]);
                    ensure!(uid != u32::MAX && gid != u32::MAX, "invalid owner");
                    if (uid, gid) != (m.uid(), m.gid()) {
                        fchown(&file, Some(uid), Some(gid))?;
                    }
                }
                // chmod после ACL может изменить маску доступа.
                let bits = mode & if self.native { 0o777 } else { 0o700 };
                file.set_permissions(std::fs::Permissions::from_mode(bits.into()))?;
            }
            let mut attributes = &b[offset..];
            if self.native {
                while !attributes.is_empty() {
                    let n = Le::read_u16(attributes) as usize;
                    let len = Le::read_u32(&attributes[2..]) as usize;
                    #[cfg(unix)]
                    crate::xattrs::apply(
                        &file,
                        &attributes[6..6 + n],
                        &attributes[6 + n..6 + n + len],
                    )?;
                    #[cfg(windows)]
                    crate::ntfs::apply(
                        &file,
                        &path,
                        &attributes[6..6 + n],
                        &attributes[6 + n..6 + n + len],
                    )?;
                    attributes = &attributes[6 + n + len..];
                }
            }
            #[cfg(target_os = "macos")]
            if self.native {
                use std::os::fd::AsRawFd;
                let flags = Le::read_u32(&b[9..]) & (libc::UF_HIDDEN | libc::UF_NODUMP);
                // SAFETY: дескриптор принадлежит открытой записи, флаги ограничены.
                if unsafe { libc::fchflags(file.as_raw_fd(), flags) } != 0 {
                    return Err(std::io::Error::last_os_error().into());
                }
            }
            #[cfg(windows)]
            if self.native {
                crate::ntfs::set_attributes(&file, Le::read_u32(&b[9..]))?;
            } else if mode & 0o200 == 0 && m.is_file() {
                let mut permissions = m.permissions();
                permissions.set_readonly(true);
                file.set_permissions(permissions)?;
            }
        }
        Ok(())
    }
}
fn stamp(bytes: &[u8]) -> Result<SystemTime> {
    let seconds = Le::read_i64(bytes);
    let dt = Duration::from_secs(seconds.unsigned_abs());
    let base = if seconds < 0 {
        UNIX_EPOCH.checked_sub(dt)
    } else {
        UNIX_EPOCH.checked_add(dt)
    };
    base.and_then(|t| t.checked_add(Duration::from_nanos(Le::read_u32(&bytes[8..]).into())))
        .context("invalid metadata timestamp")
}
