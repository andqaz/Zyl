//! Совместимый с Zyl SFX диапазон данных. Загрузчик не запускает вложенные файлы.
use anyhow::{Result, ensure};
use byteorder::{ByteOrder, LittleEndian as Le};
use std::{
    fs::File,
    io::{self, Read, Seek, SeekFrom, Write},
    path::Path,
};
const MARK: &[u8; 8] = b"ZYLSFX\x01\n";
struct Payload {
    file: File,
    start: u64,
    size: u64,
    pos: u64,
}
impl Seek for Payload {
    fn seek(&mut self, at: SeekFrom) -> io::Result<u64> {
        let n = match at {
            SeekFrom::Start(n) => Some(n),
            SeekFrom::Current(n) => self.pos.checked_add_signed(n),
            SeekFrom::End(n) => self.size.checked_add_signed(n),
        }
        .filter(|v| *v <= self.size)
        .ok_or_else(|| io::Error::other("invalid SFX offset"))?;
        self.file.seek(SeekFrom::Start(self.start + n))?;
        self.pos = n;
        Ok(n)
    }
}
impl Read for Payload {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        let limit = (self.size - self.pos).min(b.len() as u64) as usize;
        let n = self.file.read(&mut b[..limit])?;
        self.pos += n as u64;
        Ok(n)
    }
}
fn open(mut file: File) -> Result<(Payload, bool)> {
    let end = file.seek(SeekFrom::End(-16))?;
    let mut footer = [0; 16];
    file.read_exact(&mut footer)?;
    let size = Le::read_u64(&footer);
    ensure!(
        &footer[8..] == MARK && size >= 8 && size <= end.saturating_sub(2),
        "invalid SFX footer"
    );
    let mut data = Payload {
        file,
        start: end - size,
        size,
        pos: 0,
    };
    data.rewind()?;
    let mut magic = [0; 8];
    data.read_exact(&mut magic)?;
    data.rewind()?;
    Ok((data, &magic == b"ZYL\x1aE\x01\r\n"))
}
fn reader(file: File, password: Option<&[u8]>) -> Result<Box<dyn Read>> {
    let (data, encrypted) = open(file)?;
    ensure!(encrypted == password.is_some(), "archive password required");
    if let Some(p) = password {
        Ok(crate::seal::open(data, p)?)
    } else {
        Ok(Box::new(data))
    }
}
/// Собирает EXE из проверяемой копии архива и соседнего загрузчика.
pub fn create(src: &Path, dest: &Path, password: Option<&[u8]>) -> Result<()> {
    ensure!(
        dest.extension()
            .is_some_and(|s| s.eq_ignore_ascii_case("exe"))
    );
    let exe = std::env::current_exe()?;
    let stub_name = if exe
        .file_name()
        .is_some_and(|s| s.eq_ignore_ascii_case("zyl.exe"))
    {
        "Zyl.Unpack.exe"
    } else {
        "zyl-sfx-rs.exe"
    };
    let mut stub = File::open(exe.with_file_name(stub_name))?;
    let mut h = [0; 2];
    stub.read_exact(&mut h)?;
    ensure!(&h == b"MZ");
    stub.rewind()?;
    let mut temp = tempfile::NamedTempFile::new_in(crate::parent(dest)?)?;
    io::copy(&mut stub, &mut temp)?;
    let mut archive: Box<dyn Read> = if src.extension().is_some_and(|s| s == "001") {
        Box::new(crate::volumes::Series::open(src)?)
    } else {
        Box::new(File::open(src)?)
    };
    let size = io::copy(&mut archive, &mut temp)?;
    temp.write_all(&size.to_le_bytes())?;
    temp.write_all(MARK)?;
    temp.as_file().sync_all()?;
    crate::unpack::read(reader(temp.reopen()?, password)?, None, false)?;
    temp.persist_noclobber(dest)?;
    Ok(())
}
/// Проверяет границы и определяет необходимость запроса пароля.
pub fn encrypted(path: &Path) -> Result<bool> {
    Ok(open(File::open(path)?)?.1)
}
/// Публикует новый каталог только после проверки архива и завершения записи.
pub fn extract(path: &Path, target: &Path, password: Option<&[u8]>) -> Result<()> {
    extract_with_progress(path, target, password, |_| true)
}

/// Извлекает архив во временное дерево. Возврат false из обработчика прогресса
/// отменяет распаковку до публикации. Процент отражает прочитанные данные.
pub fn extract_with_progress(
    path: &Path,
    target: &Path,
    password: Option<&[u8]>,
    progress: impl Fn(u32) -> bool + 'static,
) -> Result<()> {
    ensure!(!target.try_exists()?, "destination exists");
    let file = File::open(path)?;
    let length = open(file.try_clone()?)?.0.size;
    let source = reader(file, password)?;
    let progress = std::rc::Rc::new(progress);
    let notify = progress.clone();
    let mut count = 0u64;
    struct Meter<F>(Box<dyn Read>, F);
    impl<F: FnMut(usize) -> bool> Read for Meter<F> {
        fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
            let n = self.0.read(buf)?;
            if !(self.1)(n) {
                return Err(io::Error::other("Cancelled"));
            }
            Ok(n)
        }
    }
    let stream = Meter(source, move |n: usize| {
        count += n as u64;
        notify((count.saturating_mul(100) / length).min(99) as u32)
    });
    let dir = tempfile::tempdir_in(crate::parent(target)?)?;
    crate::unpack::read(Box::new(stream), Some(dir.path()), false)?;
    ensure!(progress(99), "Cancelled");
    ensure!(!target.try_exists()?);
    crate::publish::directory(dir.path(), target, false, false)?;
    Ok(())
}
