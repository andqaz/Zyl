//! Перенос времени изменения и обычных битов доступа между ZIP, TAR и 7z.
//! У ZIP нет часового пояса, поэтому для воспроизводимости календарное
//! время трактуется как UTC. Привилегированные биты никогда не переносятся.
use seven::{ArchiveEntry, NtTime};
use std::{
    fs::{File, Metadata},
    time::{Duration, SystemTime, UNIX_EPOCH},
};
use time::{Date, OffsetDateTime};
use zip::{DateTime, write::SimpleFileOptions};

#[derive(Clone, Copy, Default)]
pub(crate) struct MemberMeta {
    pub modified: Option<SystemTime>,
    pub mode: Option<u32>,
}

impl MemberMeta {
    /// Тип ссылки присваивается только после разбора заголовка контейнера.
    pub(crate) fn symlink(mut self) -> Self {
        self.mode = Some(0o120777);
        self
    }
    /// Внутренняя метка TAR, не сериализуется как режим обычного файла.
    pub(crate) fn hardlink(mut self) -> Self {
        self.mode = Some(0o100777);
        self
    }
    pub(crate) fn is_hardlink(self) -> bool {
        self.mode == Some(0o100777)
    }
    pub(crate) fn is_link(self) -> bool {
        self.mode == Some(0o120777)
    }

    pub fn local(meta: &Metadata) -> Self {
        #[cfg(unix)]
        let mode = Some(std::os::unix::fs::PermissionsExt::mode(&meta.permissions()) & 0o777);
        #[cfg(not(unix))]
        let mode = (meta.is_file() && meta.permissions().readonly()).then_some(0o444);
        Self {
            modified: meta.modified().ok(),
            mode,
        }
    }

    pub fn zip(date: Option<DateTime>, mode: Option<u32>) -> Self {
        let modified = date.and_then(|v| {
            let date =
                Date::from_calendar_date(v.year().into(), v.month().try_into().ok()?, v.day())
                    .ok()?;
            Some(
                date.with_hms(v.hour(), v.minute(), v.second())
                    .ok()?
                    .assume_utc()
                    .into(),
            )
        });
        Self {
            modified,
            mode: mode.map(|m| m & 0o777),
        }
    }

    /// Восстанавливает UTC FILETIME в единицах 100 нс для 7z и WIM.
    pub(crate) fn filetime(raw: u64) -> Option<SystemTime> {
        if raw > i64::MAX as u64 {
            return None;
        }
        let base = u64::from(NtTime::UNIX_EPOCH);
        let ticks = raw.abs_diff(base);
        let delta = Duration::new(ticks / 10_000_000, ((ticks % 10_000_000) * 100) as u32);
        if raw >= base {
            UNIX_EPOCH.checked_add(delta)
        } else {
            UNIX_EPOCH.checked_sub(delta)
        }
    }

    pub fn seven(entry: &ArchiveEntry) -> Self {
        let modified = if entry.has_last_modified_date {
            Self::filetime(entry.last_modified_date.into())
        } else {
            None
        };
        Self {
            modified,
            mode: (entry.has_windows_attributes && entry.windows_attributes & 0x8000 != 0)
                .then_some((entry.windows_attributes >> 16) & 0o777)
                .or_else(|| {
                    (entry.has_windows_attributes
                        && entry.windows_attributes & 1 != 0
                        && !entry.is_directory)
                        .then_some(0o444)
                }),
        }
    }

    /// Формирует безопасные метаданные из полей TAR или PAX.
    pub fn tar(mtime: Option<u64>, mode: Option<u64>) -> Self {
        Self {
            modified: mtime
                .filter(|s| *s <= 253_402_300_799)
                .and_then(|s| UNIX_EPOCH.checked_add(Duration::from_secs(s))),
            mode: mode.map(|m| m as u32 & 0o777),
        }
    }

    pub fn zip_options<'a>(self, mut opts: SimpleFileOptions<'a>) -> SimpleFileOptions<'a> {
        if let Some(mode) = self.mode {
            opts = opts.unix_permissions(mode);
        }
        if let Some(t) = self.modified
            && let Ok(nt) = NtTime::try_from(t)
        {
            opts = opts.modified_utc(nt.into());
        }
        if let Some(t) = self.modified
            && let Ok(elapsed) = t.duration_since(UNIX_EPOCH)
            && let Ok(ts) = OffsetDateTime::from_unix_timestamp(elapsed.as_secs() as i64)
            && (1980..=2107).contains(&ts.year())
            && let Ok(date) = DateTime::from_date_and_time(
                ts.year() as u16,
                ts.month() as u8,
                ts.day(),
                ts.hour(),
                ts.minute(),
                ts.second() & !1,
            )
        {
            opts = opts.last_modified_time(date);
        }
        opts
    }

    pub fn apply_seven(self, entry: &mut ArchiveEntry) {
        if let Some(mode) = self.mode {
            let kind = if self.is_link() {
                0o120000
            } else if entry.is_directory {
                0o040000
            } else {
                0o100000
            };
            entry.has_windows_attributes = true;
            entry.windows_attributes =
                ((kind | (mode & 0o777)) << 16) | 0x8000 | if entry.is_directory { 16 } else { 0 };
        }
        if !entry.is_directory && self.mode.is_some_and(|mode| mode & 0o222 == 0) {
            entry.windows_attributes |= 1;
        }
        if let Some(t) = self.modified
            && let Ok(stamp) = NtTime::try_from(t)
        {
            entry.last_modified_date = stamp;
            entry.has_last_modified_date = true;
        }
    }

    pub fn stamp(self, file: &File) -> std::io::Result<()> {
        if let Some(t) = self.modified {
            file.set_modified(t)?;
        }
        #[cfg(windows)]
        if self
            .mode
            .is_some_and(|mode| mode & 0o777 != 0 && mode & 0o222 == 0)
        {
            let mut p = file.metadata()?.permissions();
            p.set_readonly(true);
            file.set_permissions(p)?;
        }
        #[cfg(unix)]
        if let Some(mode) = self.mode {
            use std::os::unix::fs::PermissionsExt;
            // Сохраняем исполняемость и ограничиваем запись владельцем.
            // Архив не должен выдавать setuid или доступ в обход umask.
            let allowed = file.metadata()?.permissions().mode();
            let bits = 0o400 | (mode & (allowed | ((allowed & 0o444) >> 2)) & 0o755);
            // Новый файл часто уже имеет требуемый режим. Проверяем также
            // специальные биты, чтобы не пропустить их обязательное снятие.
            if allowed & 0o7777 != bits {
                file.set_permissions(std::fs::Permissions::from_mode(bits))?;
            }
        }
        Ok(())
    }
}
