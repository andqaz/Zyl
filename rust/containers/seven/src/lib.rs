//! Контейнер 7z. Разделяет каталог, граф потоков и кодирование содержимого.
//! Метаданные доступны до извлечения, распаковка идёт по блокам.
mod aes;
mod catalog;
mod decode;
mod header;
mod parallel;
mod read;
mod write;
use anyhow::{Result, ensure};
pub use read::ArchiveReader;
use std::{
    path::Path,
    time::{SystemTime, UNIX_EPOCH},
};
pub use write::{ArchiveWriter, PreparedEntry};
use zeroize::Zeroizing;
use zyl_codecs::branch::Arch;
const SIGNATURE: &[u8] = b"7z\xbc\xaf\x27\x1c";
const AES: &[u8] = &[6, 241, 7, 1];
const BCJ2: &[u8] = &[3, 3, 1, 27];
const LZMA2: &[u8] = &[33];
const HEADER_LIMIT: u64 = 256 << 20;
const MAX_ENTRIES: usize = 4_000_000;
/// Пароль 7z в кодировке UTF-16LE.
#[derive(Default, Clone)]
pub struct Password(Zeroizing<Vec<u8>>);
impl Password {
    /// Создаёт представление для алгоритма получения ключа.
    pub fn new(text: &str) -> Self {
        Self(Zeroizing::new(
            text.encode_utf16().flat_map(u16::to_le_bytes).collect(),
        ))
    }
    /// Отсутствующий пароль.
    pub fn empty() -> Self {
        Self::default()
    }
}
/// Время изменения в единицах FILETIME.
#[derive(Clone, Copy, Default)]
pub struct NtTime(u64);
impl NtTime {
    /// Начало эпохи Unix.
    pub const UNIX_EPOCH: Self = Self(116444736000000000);
}
impl From<NtTime> for u64 {
    fn from(t: NtTime) -> Self {
        t.0
    }
}
impl TryFrom<SystemTime> for NtTime {
    type Error = std::num::TryFromIntError;
    fn try_from(t: SystemTime) -> std::result::Result<Self, Self::Error> {
        let ticks = match t.duration_since(UNIX_EPOCH) {
            Ok(v) => v.as_nanos() as i128 / 100,
            Err(e) => -(e.duration().as_nanos() as i128 / 100),
        };
        Ok(Self((Self::UNIX_EPOCH.0 as i128 + ticks).try_into()?))
    }
}
/// Метаданные одного элемента каталога.
#[derive(Default, Clone)]
pub struct ArchiveEntry {
    name: String,
    size: u64,
    crc: Option<u32>,
    pub has_stream: bool,
    pub is_directory: bool,
    anti: bool,
    pub windows_attributes: u32,
    pub has_windows_attributes: bool,
    pub last_modified_date: NtTime,
    pub has_last_modified_date: bool,
}
impl ArchiveEntry {
    /// Новый обычный файл.
    pub fn new_file(name: &str) -> Self {
        Self {
            name: name.into(),
            has_stream: true,
            ..Default::default()
        }
    }
    /// Новый каталог без данных.
    pub fn new_directory(name: &str) -> Self {
        Self {
            name: name.into(),
            is_directory: true,
            ..Default::default()
        }
    }
    /// Считывает метаданные без перехода по символическим ссылкам.
    pub fn from_path(path: &Path, name: String) -> Result<Self> {
        Ok(Self::from_metadata(&path.symlink_metadata()?, name))
    }
    /// Использует метаданные обхода без повторного открытия каждого пути.
    pub fn from_metadata(m: &std::fs::Metadata, name: String) -> Self {
        let t = m.modified().ok().and_then(|t| NtTime::try_from(t).ok());
        #[cfg(unix)]
        let attr = {
            use std::os::unix::fs::PermissionsExt;
            (m.permissions().mode() << 16) | 0x8000 | if m.is_dir() { 16 } else { 0 }
        };
        #[cfg(windows)]
        let attr = {
            use std::os::windows::fs::MetadataExt;
            m.file_attributes()
        };
        Self {
            name,
            is_directory: m.is_dir(),
            has_stream: m.is_file() && m.len() > 0,
            size: if m.is_file() { m.len() } else { 0 },
            windows_attributes: attr,
            has_windows_attributes: true,
            last_modified_date: t.unwrap_or_default(),
            has_last_modified_date: t.is_some(),
            ..Default::default()
        }
    }
    /// Имя с разделителями архива.
    pub fn name(&self) -> &str {
        &self.name
    }
    /// Размер несжатых данных.
    pub fn size(&self) -> u64 {
        self.size
    }
    /// Признак каталога.
    pub fn is_directory(&self) -> bool {
        self.is_directory
    }
    /// Признак команды удаления в инкрементальном архиве.
    pub fn is_anti_item(&self) -> bool {
        self.anti
    }
}
#[derive(Default, Clone)]
struct Coder {
    id: Vec<u8>,
    props: Vec<u8>,
    inputs: usize,
    start: usize,
    size: u64,
}
#[derive(Default, Clone)]
struct Segment {
    offset: u64,
    size: u64,
    crc: Option<u32>,
}
/// Блок связанных потоков и диапазонов входного файла.
#[derive(Default, Clone)]
pub struct Block {
    coders: Vec<Coder>,
    links: Vec<Option<usize>>,
    packed: Vec<(usize, Segment)>,
    last: usize,
    crc: Option<u32>,
    members: Vec<(u64, Option<u32>)>,
}
impl Block {
    fn size(&self) -> u64 {
        self.coders[self.last].size
    }
}
/// Индекс архива в порядке хранения.
#[derive(Default)]
pub struct Archive {
    pub files: Vec<ArchiveEntry>,
    pub blocks: Vec<Block>,
}
fn filter_id(a: Arch) -> &'static [u8] {
    match a {
        Arch::X86 => &[3, 3, 1, 3],
        Arch::Ppc => &[3, 3, 2, 5],
        Arch::Ia64 => &[3, 3, 4, 1],
        Arch::Arm => &[3, 3, 5, 1],
        Arch::Thumb => &[3, 3, 7, 1],
        Arch::Sparc => &[3, 3, 8, 5],
        Arch::Arm64 => &[10],
        Arch::RiscV => &[11],
    }
}
fn checksum(value: Option<u32>, got: u32) -> Result<()> {
    ensure!(value.is_none_or(|v| v == got), "7z CRC mismatch");
    Ok(())
}
