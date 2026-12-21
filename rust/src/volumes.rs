//! Нумерованные тома ZYL, ZIP и 7z. Чтение требует только одного открытого дескриптора.
//! При создании первый том публикуется последним, после проверки остальных частей.
use anyhow::{Context, Result, ensure};
use std::{
    fs::{self, File},
    io::{self, Read, Seek, SeekFrom, Write},
    path::{Path, PathBuf},
};
pub(crate) fn name(base: &Path, n: u64) -> PathBuf {
    let mut s = base.as_os_str().to_owned();
    s.push(format!(".{n:03}"));
    s.into()
}
pub(crate) struct Series {
    base: PathBuf,
    pub(crate) width: u64,
    pub(crate) size: u64,
    pos: u64,
    current: Option<(u64, File)>,
}
impl Series {
    pub(crate) fn open(first: &Path) -> Result<Self> {
        let base = first.with_extension("");
        ensure!(matches!(
            crate::format(&base)?,
            crate::Format::Zip | crate::Format::Seven | crate::Format::Zyl
        ));
        let width = fs::symlink_metadata(first)?.len();
        ensure!(width > 0 && width <= 1 << 50);
        let mut size = 0;
        for n in 1..=100001 {
            match fs::symlink_metadata(name(&base, n)) {
                Ok(m) => {
                    ensure!(
                        m.is_file()
                            && size % width == 0
                            && m.len() > 0
                            && m.len() <= width
                            && n <= 100000
                    );
                    size += m.len();
                    ensure!(size <= 1 << 50)
                }
                Err(e) if e.kind() == io::ErrorKind::NotFound => {
                    // Полный том может быть последним. Следующий за пропуском
                    // файл подтверждает разрыв без обхода всего каталога.
                    if size % width == 0 && n < 100000 {
                        match fs::symlink_metadata(name(&base, n + 1)) {
                            Ok(m) if m.is_file() => anyhow::bail!("missing volume .{n:03}"),
                            Err(err) if err.kind() != io::ErrorKind::NotFound => {
                                return Err(err.into());
                            }
                            _ => {}
                        }
                    }
                    break;
                }
                Err(e) => return Err(e.into()),
            }
        }
        ensure!(size > 0);
        Ok(Self {
            base,
            width,
            size,
            pos: 0,
            current: None,
        })
    }
}
impl Seek for Series {
    fn seek(&mut self, at: SeekFrom) -> io::Result<u64> {
        self.pos = match at {
            SeekFrom::Start(n) => Some(n),
            SeekFrom::End(n) => self.size.checked_add_signed(n),
            SeekFrom::Current(n) => self.pos.checked_add_signed(n),
        }
        .ok_or_else(|| io::Error::other("invalid position"))?;
        self.current = None;
        Ok(self.pos)
    }
}
impl Read for Series {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        if b.is_empty() || self.pos >= self.size {
            return Ok(0);
        }
        let number = self.pos / self.width + 1;
        let at = self.pos % self.width;
        if self.current.as_ref().is_none_or(|(n, _)| *n != number) {
            let mut file = File::open(name(&self.base, number))?;
            file.seek(SeekFrom::Start(at))?;
            self.current = Some((number, file))
        }
        let n = b
            .len()
            .min((self.width - at).min(self.size - self.pos) as usize);
        let (_, f) = self
            .current
            .as_mut()
            .ok_or_else(|| io::Error::other("missing volume"))?;
        f.read_exact(&mut b[..n])?;
        self.pos += n as u64;
        Ok(n)
    }
}
/// Записывает нумерованные части указанной ширины, не заменяя существующие пути.
pub fn pack(
    src: &Path,
    base: &Path,
    level: i32,
    width: u64,
    password: Option<&[u8]>,
) -> Result<()> {
    pack_options(src, base, level, width, password, false)
}
/// Сжимает дерево до разделения на тома, сохраняя кодеки выбранного профиля.
pub fn pack_options(
    src: &Path,
    base: &Path,
    level: i32,
    width: u64,
    password: Option<&[u8]>,
    dense: bool,
) -> Result<()> {
    pack_profile(
        src,
        base,
        level,
        width,
        password,
        dense,
        crate::SevenProfile {
            solid: true,
            ppmd: false,
        },
    )
}
pub(crate) fn pack_profile(
    src: &Path,
    base: &Path,
    level: i32,
    width: u64,
    password: Option<&[u8]>,
    dense: bool,
    seven: crate::SevenProfile,
) -> Result<()> {
    ensure!((1024..=1 << 50).contains(&width) && (0..=9).contains(&level));
    ensure!(!base.try_exists()?);
    let kind = crate::format(base)?;
    ensure!(matches!(
        kind,
        crate::Format::Zip | crate::Format::Seven | crate::Format::Zyl
    ));
    crate::check_password(kind, password)?;
    ensure!(!dense || kind == crate::Format::Zyl);
    let dir = crate::parent(base)?.canonicalize()?;
    ensure!(!dir.starts_with(src.canonicalize()?));
    let workspace = crate::workspace::Workspace::start(&dir)?;
    let mut stream = tempfile::tempfile_in(workspace.path())?;
    if kind == crate::Format::Zip {
        crate::zip_io::pack(src, &mut stream, level, password)?
    } else if kind == crate::Format::Seven {
        crate::containers::pack(kind, src, &mut stream, level as u32, password, seven)?
    } else if let Some(pw) = password {
        crate::seal::write(&mut stream, pw, |w| {
            crate::pack::write(src, w, level, dense)
        })?
    } else {
        crate::pack::write(src, &mut stream, level, dense)?
    }
    publish(stream, base, width, workspace.path())
}
pub(crate) fn publish(mut stream: File, base: &Path, width: u64, dir: &Path) -> Result<()> {
    let size = stream.metadata()?.len();
    let count = size.div_ceil(width);
    ensure!(count <= 100000);
    for n in 1..=count + 1 {
        ensure!(!name(base, n).try_exists()?, "existing volume")
    }
    let mut buf = vec![0; 1024 * 1024];
    for n in (1..=count).rev() {
        let mut tmp = tempfile::NamedTempFile::new_in(dir)?;
        crate::control::checkpoint()?;
        let pos = (n - 1) * width;
        stream.seek(SeekFrom::Start(pos))?;
        let mut left = width.min(size - pos);
        while left > 0 {
            let m = buf.len().min(left as usize);
            stream.read_exact(&mut buf[..m])?;
            tmp.write_all(&buf[..m])?;
            left -= m as u64
        }
        tmp.as_file().sync_all()?;
        tmp.persist_noclobber(name(base, n))
            .context("publish volume")?;
    }
    Ok(())
}
