//! Потоковый перенос записей ZYL без извлечения дерева на диск.
//! Выходной индекс строится заново по фактическим смещениям новых записей.
use crate::{pack, unpack};
use anyhow::{Context, Result, ensure};
use byteorder::{LittleEndian as Le, WriteBytesExt};
use std::{
    fs::File,
    io::{self, Read, Write},
    path::Path,
};

pub(crate) struct Header<'a> {
    pub path: &'a str,
    pub kind: u8,
    pub size: u64,
    pub time: (i64, u32),
    pub mode: u16,
}
pub(crate) struct Sink<'a, 'b> {
    pub writer: &'a mut pack::Writer<'b>,
    pub legacy: bool,
}
impl Sink<'_, '_> {
    pub(crate) fn header(&mut self, h: Header<'_>) -> Result<()> {
        let name = h.path.rsplit('/').next().context("missing name")?;
        if h.kind != 2 {
            self.writer.mark(h.path)?
        }
        if self.legacy {
            ensure!(
                matches!(h.kind, 1 | 2),
                "legacy compact cannot encode links or special nodes"
            );
            ensure!(
                name.len() <= 255 && h.path.len() <= 4096,
                "legacy path too long"
            )
        }
        self.writer.write_u8(h.kind)?;
        self.writer.write_u64::<Le>(h.size)?;
        if self.legacy {
            let ns = i128::from(h.time.0) * 1_000_000_000 + i128::from(h.time.1);
            self.writer.write_i64::<Le>(ns.try_into()?)?;
        } else {
            self.writer.write_i64::<Le>(h.time.0)?;
        }
        self.writer.write_u16::<Le>(h.mode)?;
        self.writer.write_u16::<Le>(name.len().try_into()?)?;
        if !self.legacy {
            self.writer.write_u32::<Le>(h.time.1)?;
        }
        self.writer.write_all(name.as_bytes())?;
        Ok(())
    }
    pub(crate) fn metadata(&mut self, raw: &[u8]) -> Result<()> {
        if !self.legacy {
            if raw.is_empty() {
                let mut b = [0u8; 41];
                b[0] = crate::metadata::SYSTEM;
                self.writer.write_u32::<Le>(41)?;
                self.writer.write_all(&b)?;
            } else {
                self.writer.write_u32::<Le>(raw.len().try_into()?)?;
                self.writer.write_all(raw)?;
            }
        }
        Ok(())
    }
    pub(crate) fn body(
        &mut self,
        input: &mut dyn Read,
        runs: &[(u64, u64)],
        size: u64,
    ) -> Result<()> {
        let mut end = 0;
        for &(start, len) in runs {
            if self.legacy && start > end {
                io::copy(&mut io::repeat(0).take(start - end), self.writer)?;
            }
            ensure!(io::copy(&mut input.take(len), self.writer)? == len);
            end = start + len;
        }
        if self.legacy && end < size {
            io::copy(&mut io::repeat(0).take(size - end), self.writer)?;
        }
        Ok(())
    }
}

/// Создаёт архив для старых читателей compact 0.4 без ссылок и расширений снимка.
pub fn compact(src: &Path, dest: &Path) -> Result<()> {
    let profile = pack::Profile {
        legacy: true,
        ..Default::default()
    };
    let emit = |out: &mut dyn Write| pack::write_replay(src, out, 5, profile, None).map(|_| ());
    if dest != Path::new("-") {
        ensure!(
            !crate::parent(dest)?
                .canonicalize()?
                .starts_with(src.canonicalize()?)
        );
    }
    publish(dest, emit)
}
/// Преобразует поток ZYL в compact 0.4 или snapshot 0.12. Знак «-» обозначает
/// стандартный поток. При ошибке в stdout может остаться неполный результат.
pub fn convert(src: &Path, dest: &Path, legacy: bool) -> Result<()> {
    let input: Box<dyn Read> = if src == Path::new("-") {
        Box::new(io::stdin())
    } else if src.extension().is_some_and(|s| s == "001") {
        Box::new(crate::volumes::Series::open(src)?)
    } else {
        Box::new(File::open(src)?)
    };
    let emit = |out: &mut dyn Write| -> Result<()> {
        let profile = pack::Profile {
            legacy,
            ..Default::default()
        };
        pack::stream_inner(out, 5, profile, None, |writer| {
            unpack::transcode(input, &mut Sink { writer, legacy })
        })?;
        Ok(())
    };
    publish(dest, emit)
}
/// Перепаковывает ZYL напрямую, сохраняя метаданные, связи и разреженные
/// диапазоны даже при смене ОС. Проверку и публикацию выполняет repack.
pub(crate) fn snapshot(
    src: &Path,
    out: &mut File,
    level: i32,
    password: Option<&[u8]>,
) -> Result<()> {
    let input = crate::catalog::open(src, password)?;
    let emit = |output: &mut dyn Write| {
        pack::stream_inner(output, level, Default::default(), None, |writer| {
            unpack::transcode(
                input,
                &mut Sink {
                    writer,
                    legacy: false,
                },
            )
        })?;
        Ok(())
    };
    match password {
        Some(p) => crate::seal::write(out, p, emit),
        None => emit(out),
    }
}
fn publish(dest: &Path, emit: impl FnOnce(&mut dyn Write) -> Result<()>) -> Result<()> {
    if dest == Path::new("-") {
        let mut out = io::BufWriter::with_capacity(256 << 10, io::stdout().lock());
        emit(&mut out)?;
        out.flush()?;
    } else {
        ensure!(!dest.try_exists()?);
        let ws = crate::workspace::Workspace::start(crate::parent(dest)?)?;
        let mut temp = tempfile::NamedTempFile::new_in(ws.path())?;
        emit(temp.as_file_mut())?;
        temp.as_file().sync_all()?;
        unpack::read(Box::new(temp.reopen()?), None, false)?;
        temp.persist_noclobber(dest)?;
    }
    Ok(())
}
