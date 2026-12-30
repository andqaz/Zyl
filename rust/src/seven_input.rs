//! Предварительное чтение коротких файлов одного Solid-блока.
//! Обход задаёт порядок записей. Работники открывают независимые файлы,
//! проверяют их по дескриптору и возвращают байты до начала кодирования.
use anyhow::{Result, ensure};
use rayon::prelude::*;
use std::{
    fs::{File, Metadata},
    io::{self, Cursor, Read},
    path::PathBuf,
    time::SystemTime,
};

const SMALL: u64 = 64 << 10;
#[cfg(windows)]
const MIN_BATCH: usize = 12;

/// Ограничивает число открытых дескрипторов независимо от числа файлов
/// в словаре. Дополнительные короткие записи занимают до 4 МиБ на блок.
pub(super) const OPEN_LIMIT: usize = 128;
const MAX_MEMBERS: usize = 1024;
const SMALL_BLOCK: u64 = 4 << 20;

/// Останавливает набор до открытия следующего файла. Большой поток
/// остаётся на диске даже при превышении порога последней записью.
pub(super) fn full(count: usize, open: usize, bytes: u64) -> bool {
    open >= OPEN_LIMIT
        || count >= MAX_MEMBERS
        || (count >= OPEN_LIMIT && bytes >= SMALL_BLOCK)
        || bytes >= 64 << 20
}

/// Первый файл остаётся открытым для определения фильтра машинного кода.
pub(super) enum Source {
    File(File),
    Pending(PathBuf, usize, SystemTime),
    Memory(Cursor<Vec<u8>>),
}
impl Source {
    /// Откладывает открытие только для коротких записей после первой.
    pub(super) fn pending(path: &std::path::Path, meta: &Metadata) -> Result<Self> {
        if meta.len() > SMALL {
            return Ok(Self::File(File::open(path)?));
        }
        Ok(Self::Pending(
            path.to_owned(),
            meta.len() as usize,
            meta.modified()?,
        ))
    }
    /// Проверяет отложенный файл и заменяет его буфером до запуска кодера.
    pub(super) fn prepare(&mut self) -> Result<()> {
        let Self::Pending(path, size, modified) = self else {
            return Ok(());
        };
        crate::control::checkpoint()?;
        let mut file = File::open(path)?;
        let mut data = vec![0; *size];
        file.read_exact(&mut data)?;
        let meta = file.metadata()?;
        ensure!(
            meta.is_file() && meta.len() == *size as u64 && meta.modified()? == *modified,
            "7z input changed"
        );
        *self = Self::Memory(Cursor::new(data));
        Ok(())
    }
}
impl Read for Source {
    fn read(&mut self, data: &mut [u8]) -> io::Result<usize> {
        match self {
            Self::File(file) => file.read(data),
            Self::Memory(bytes) => bytes.read(data),
            Self::Pending(..) => Err(io::Error::other("7z source not prepared")),
        }
    }
}

/// В Windows независимые короткие записи читаются ограниченным пулом.
#[cfg(windows)]
pub(super) fn prepare(batch: &mut [Source], pool: &mut Option<rayon::ThreadPool>) -> Result<()> {
    if batch
        .iter()
        .filter(|x| matches!(x, Source::Pending(..)))
        .count()
        < MIN_BATCH
    {
        return batch.iter_mut().try_for_each(Source::prepare);
    }
    if pool.is_none() {
        let count = crate::classic_output::seven_workers();
        *pool = Some(rayon::ThreadPoolBuilder::new().num_threads(count).build()?);
    }
    if let Some(pool) = pool {
        pool.install(|| batch.par_iter_mut().try_for_each(Source::prepare))?;
    }
    Ok(())
}

/// Более крупные файлы читаются напрямую без промежуточного буфера.
pub(super) const MAX_INDEPENDENT: u64 = 8 << 20;
const BATCH_BYTES: u64 = 32 << 20;

/// Задания хранят только путь и метаданные до запуска на рабочем потоке.
/// Очередь ограничена 128 файлами и 40 МиБ несжатых данных.
#[derive(Default)]
pub(super) struct Independent {
    entries: Vec<(seven::ArchiveEntry, Source)>,
    bytes: u64,
}

impl Independent {
    /// Откладывает открытие файла и запоминает размер и время изменения.
    /// Возвращает true при заполнении очереди или ошибку чтения времени файла.
    pub(super) fn enqueue(
        &mut self,
        path: &std::path::Path,
        name: &str,
        meta: &Metadata,
    ) -> Result<bool> {
        self.entries.push((
            seven::ArchiveEntry::from_metadata(meta, name.to_owned()),
            Source::Pending(path.to_owned(), meta.len() as usize, meta.modified()?),
        ));
        self.bytes += meta.len();
        Ok(self.entries.len() >= 128 || self.bytes >= BATCH_BYTES)
    }

    /// Завершает кодирование перед сменой типа записи или закрытием архива.
    /// Ошибки чтения и отмены прерывают публикацию всего архива.
    pub(super) fn flush<W: io::Write + io::Seek>(
        &mut self,
        writer: &mut seven::ArchiveWriter<W>,
        level: u32,
    ) -> Result<()> {
        if self.entries.is_empty() {
            return Ok(());
        }
        let encode = |(entry, mut source): (seven::ArchiveEntry, Source)| -> Result<_> {
            source.prepare()?;
            let Source::Memory(data) = source else {
                anyhow::bail!("missing 7z buffer")
            };
            seven::PreparedEntry::encode_buffered(entry, data.into_inner(), level)
        };
        let pending = std::mem::take(&mut self.entries);
        let bytes = std::mem::take(&mut self.bytes);
        let encoded: Vec<Result<_>> =
            if pending.len() >= 12 || (pending.len() > 1 && bytes >= SMALL) {
                pending.into_par_iter().map(encode).collect()
            } else {
                pending.into_iter().map(encode).collect()
            };
        for item in encoded {
            crate::control::checkpoint()?;
            writer.append_prepared(item?)?;
        }
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn solid_limits_are_independent() {
        assert!(!full(128, 64, SMALL_BLOCK - 1));
        assert!(full(128, 64, SMALL_BLOCK));
        assert!(full(128, 128, 128));
        assert!(!full(1023, 1, 1023));
        assert!(full(1024, 1, 1024));
        assert!(full(1, 1, 64 << 20));
    }

    #[test]
    fn changed_pending_file_is_rejected() -> Result<()> {
        let dir = tempfile::tempdir()?;
        let path = dir.path().join("тест.txt");
        std::fs::write(&path, b"abc")?;
        let mut source = Source::pending(&path, &path.metadata()?)?;
        std::fs::write(&path, b"abcd")?;
        assert!(source.prepare().is_err());
        Ok(())
    }
}
