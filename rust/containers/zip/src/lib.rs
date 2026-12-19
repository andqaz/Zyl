//! Контейнер ZIP/ZIP64. Чтение через центральный каталог и независимая
//! потоковая запись. Имена декодируются политикой вызывающего приложения.
mod crypto;
mod read;
pub mod write;
use anyhow::{Result, ensure};
pub use read::{ZipArchive, ZipFile};
pub use write::ZipWriter;

/// Метод хранения записи в ZIP.
#[derive(Clone, Copy, PartialEq, Default)]
pub enum CompressionMethod {
    Stored,
    #[default]
    Deflated,
}
/// Профиль записи WinZip AES.
#[derive(Clone, Copy)]
pub enum AesMode {
    Aes256,
}
/// Локальная календарная дата из заголовка ZIP.
#[derive(Clone, Copy, Debug)]
pub struct DateTime(u16, u16);
impl Default for DateTime {
    fn default() -> Self {
        Self(33, 0)
    }
}
impl DateTime {
    /// Проверяет календарные поля DOS до передачи метаданных файловой системе.
    pub fn try_from_msdos(day: u16, clock: u16) -> Result<Self> {
        let t = Self(day, clock);
        ensure!(
            (1..=12).contains(&t.month())
                && t.day() > 0
                && t.hour() < 24
                && t.minute() < 60
                && t.second() < 60
        );
        Ok(t)
    }
    /// Кодирует время с точностью до двух секунд.
    pub fn from_date_and_time(y: u16, m: u8, d: u8, h: u8, min: u8, s: u8) -> Result<Self> {
        ensure!((1980..=2107).contains(&y) && m <= 12 && d <= 31 && h < 24 && min < 60 && s < 60);
        Self::try_from_msdos(
            ((y - 1980) << 9) | ((m as u16) << 5) | d as u16,
            ((h as u16) << 11) | ((min as u16) << 5) | (s / 2) as u16,
        )
    }
    /// Календарный год.
    pub fn year(self) -> u16 {
        1980 + (self.0 >> 9)
    }
    /// Номер месяца.
    pub fn month(self) -> u8 {
        ((self.0 >> 5) & 15) as u8
    }
    /// День месяца.
    pub fn day(self) -> u8 {
        (self.0 & 31) as u8
    }
    /// Часы.
    pub fn hour(self) -> u8 {
        (self.1 >> 11) as u8
    }
    /// Минуты.
    pub fn minute(self) -> u8 {
        ((self.1 >> 5) & 63) as u8
    }
    /// Секунды.
    pub fn second(self) -> u8 {
        ((self.1 & 31) * 2) as u8
    }
}
#[derive(Default)]
struct Entry {
    name: Vec<u8>,
    text: String,
    flags: u16,
    method: u16,
    date: DateTime,
    modified_utc: Option<u64>,
    crc: u32,
    size: u64,
    packed: u64,
    offset: u64,
    mode: u32,
    aes: Option<(u16, u8)>,
    wide: bool,
}
