//! Ограниченный по времени и объёму потоковый каталог Quick Look.
//! Не вызывает внешние программы и не записывает файлы.
use crate::containers::{Format, decoder, format};
use anyhow::{Context, Result, ensure};
use std::{
    fs::File,
    io::{self, Read},
    path::Path,
    time::{Duration, Instant},
};
const LIMIT: u64 = 2 << 30;
struct Budget {
    inner: Box<dyn Read>,
    deadline: Instant,
    left: u64,
}
impl Read for Budget {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        if Instant::now() > self.deadline || self.left == 0 {
            return Err(io::Error::other("preview limit"));
        }
        let n = buf.len().min(self.left as usize);
        let got = self.inner.read(&mut buf[..n])?;
        self.left -= got as u64;
        Ok(got)
    }
}
/// Передаёт проверенные имена и размеры в обработчик просмотра.
/// Обработчик может вернуть ошибку для немедленного прекращения обхода.
pub fn visit(path: &Path, mut entry: impl FnMut(&str, u64, bool) -> Result<()>) -> Result<()> {
    let deadline = Instant::now() + Duration::from_secs(10);
    let mut count = 0;
    let mut total = 0;
    let mut emit = |name: &str, size: u64, dir: bool| -> Result<()> {
        ensure!(
            Instant::now() <= deadline
                && count < 120000
                && size <= LIMIT - total
                && !name.contains('\0')
                && name.len() <= 65535,
            "preview limit"
        );
        total += size;
        count += 1;
        entry(name, size, dir)
    };
    if crate::external::handles(path) {
        let rows = crate::external::native_catalog(path, None)?
            .ok_or_else(|| anyhow::anyhow!("unsupported image"))?;
        ensure!(rows.iter().all(|row| !row.encrypted), "encrypted preview");
        for row in rows {
            emit(&row.name, row.size, row.directory)?;
        }
        return Ok(());
    }
    if matches!(format(path), Ok(Format::Zip | Format::Seven)) {
        let (rows, _) = crate::viewer::entries(path, None)?;
        for row in rows {
            emit(&row.name, row.size, row.directory)?;
        }
        return Ok(());
    }
    let f = File::open(path)?;
    let bounded = |inner: Box<dyn Read>| Budget {
        inner,
        deadline,
        left: LIMIT + 1,
    };
    let kind = format(path);
    if matches!(kind, Ok(Format::Zyl)) {
        return crate::unpack::visit(
            Box::new(bounded(Box::new(f))),
            None,
            |name, size, dir, _, _| {
                emit(name, size, dir)?;
                Ok(false)
            },
        );
    }
    if let Ok(kind) = kind {
        crate::tar_reader::visit(bounded(decoder(kind, f)?), |name, dir, size, _, _| {
            emit(name, size, dir)?;
            Ok(false)
        })?;
        return Ok(());
    }
    let mut input = bounded(decoder(crate::containers::single_format(path)?, f)?);
    let size = io::copy(&mut input, &mut io::sink())?;
    let name = path
        .file_stem()
        .and_then(|s| s.to_str())
        .context("missing stem")?;
    emit(name, size, false)
}
