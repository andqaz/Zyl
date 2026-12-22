//! Дисковая сессия создания ZYL для CLI и SDK. Прерванный поток остаётся рядом
//! с назначением. Повторный запуск не меняет исходный журнал до полной проверки.
use crate::{pack, replay::Replay, seal, volumes, workspace::Workspace};
use anyhow::{Context, Result, ensure};
use sha2::{Digest, Sha256};
use std::{
    fs::{self, File},
    io::{Read, Write},
    path::{Path, PathBuf},
};

/// Параметры, влияющие на совместимость контрольной точки.
#[derive(Clone, Copy)]
pub struct Options {
    pub level: i32,
    pub dense: bool,
    pub solid: bool,
    pub binary: bool,
    pub volume: u64,
    pub parity: Option<usize>,
    pub verify: bool,
    pub resume: bool,
}
fn suffix(path: &Path, s: &str) -> PathBuf {
    let mut p = path.as_os_str().to_owned();
    p.push(s);
    p.into()
}
fn regular(path: &Path) -> Result<File> {
    ensure!(
        path.symlink_metadata()?.is_file(),
        "not a regular session file"
    );
    let f = File::open(path)?;
    ensure!(f.metadata()?.is_file());
    Ok(f)
}
fn signature(source: &Path, target: &Path, o: Options) -> Result<[u8; 32]> {
    let mut h = Sha256::new_with_prefix(b"Zyl Rust session 1");
    for path in [source.canonicalize()?, target.to_owned()] {
        let b = path.as_os_str().as_encoded_bytes();
        h.update((b.len() as u64).to_le_bytes());
        h.update(b);
    }
    h.update(o.level.to_le_bytes());
    h.update([o.dense as u8, o.parity.unwrap_or(0) as u8]);
    h.update([o.solid as u8, o.binary as u8]);
    h.update(o.volume.to_le_bytes());
    Ok(h.finalize().into())
}
fn state(path: &Path, id: &[u8; 32], pw: Option<&[u8]>, resume: bool) -> Result<File> {
    if resume {
        ensure!(path.symlink_metadata()?.is_file());
        let f = File::options().read(true).write(true).open(path)?;
        f.try_lock()?;
        let mut data = vec![];
        let mut reader: Box<dyn Read> = if let Some(pass) = pw {
            seal::open(f.try_clone()?, pass)?
        } else {
            Box::new(f.try_clone()?)
        };
        reader.by_ref().take(33).read_to_end(&mut data)?;
        ensure!(data == id, "different source or options");
        drop(reader);
        return Ok(f);
    }
    let mut f = File::create_new(path)?;
    f.try_lock()?;
    if let Some(pass) = pw {
        seal::write(&mut f, pass, |out| Ok(out.write_all(id)?))?
    } else {
        f.write_all(id)?
    }
    f.sync_all()?;
    Ok(f)
}
fn snapshot(
    source: &Path,
    out: &mut File,
    o: Options,
    pw: Option<&[u8]>,
    prev: Option<Replay>,
    wide: bool,
) -> Result<usize> {
    let mut reused = 0;
    let encode = |w: &mut dyn Write| -> Result<()> {
        reused = pack::write_replay(
            source,
            w,
            o.level,
            pack::Profile {
                legacy: false,
                dense: o.dense,
                solid: o.solid,
                wide,
                binary: o.binary,
            },
            prev,
        )?;
        Ok(())
    };
    if let Some(pass) = pw {
        seal::write(out, pass, encode)?
    } else {
        encode(out)?
    }
    out.sync_all()?;
    Ok(reused)
}
/// Пишет ZYL в непозиционируемый поток, включая шифрование. При ошибке
/// получатель обязан отбросить неполный результат.
pub fn write_to(
    source: &Path,
    output: &mut dyn Write,
    o: Options,
    pw: Option<&[u8]>,
) -> Result<()> {
    write_with_dictionary(source, output, o, pw, false)
}

/// Пишет поток с выбором словаря. Solid64 требует декодер версии 13.
pub fn write_with_dictionary(
    source: &Path,
    output: &mut dyn Write,
    o: Options,
    pw: Option<&[u8]>,
    wide: bool,
) -> Result<()> {
    ensure!(!wide || o.solid);
    ensure!(
        !o.resume && !o.verify && o.parity.is_none() && o.volume == 0,
        "stream output cannot resume, verify or split"
    );
    validate(o, pw)?;
    let emit = |dst: &mut dyn Write| {
        pack::write_replay(
            source,
            dst,
            o.level,
            pack::Profile {
                legacy: false,
                dense: o.dense,
                solid: o.solid,
                wide,
                binary: o.binary,
            },
            None,
        )
        .map(|_| ())
    };
    if let Some(pass) = pw {
        seal::write(output, pass, emit)
    } else {
        emit(output)
    }
}
/// Создаёт снимок или возобновляет прерванную запись без перезаписи чужих результатов.
/// Возвращает число подтверждённых повторно использованных кадров.
pub fn create(source: &Path, target: &Path, o: Options, pw: Option<&[u8]>) -> Result<usize> {
    create_with_dictionary(source, target, o, pw, false)
}

/// Создаёт либо возобновляет архив. При wide=true каждая группа из 64 кадров
/// получает собственный словарь, несовместимый со старыми декодерами.
pub fn create_with_dictionary(
    source: &Path,
    target: &Path,
    o: Options,
    pw: Option<&[u8]>,
    wide: bool,
) -> Result<usize> {
    ensure!(!wide || o.solid);
    ensure!(
        target
            .extension()
            .is_some_and(|e| e.eq_ignore_ascii_case("zyl"))
    );
    validate(o, pw)?;
    let root = crate::parent(target)?.canonicalize()?;
    ensure!(
        !root.starts_with(source.canonicalize()?) && (o.resume || !target.try_exists()?),
        "invalid output location"
    );
    let dest = root.join(target.file_name().context("output name")?);
    let dir = suffix(&dest, ".partial-rs");
    let rec = suffix(&dest, ".rec");
    let first = if o.volume == 0 {
        dest.clone()
    } else {
        volumes::name(&dest, 1)
    };
    ensure!(
        o.resume || (!first.try_exists()? && (o.parity.is_none() || !rec.try_exists()?)),
        "destination exists"
    );
    let mut id = signature(source, &dest, o)?;
    if wide {
        id = Sha256::new_with_prefix(b"solid64")
            .chain_update(id)
            .finalize()
            .into();
    }
    // Для единственного файла текущая сессия уже владеет временным именем.
    let workspace = (o.resume || o.volume != 0 || o.parity.is_some())
        .then(|| Workspace::start(&root))
        .transpose()?;
    let scratch = workspace.as_ref().map_or(root.as_path(), |w| w.path());
    if o.resume {
        ensure!(
            dir.symlink_metadata()?.is_dir(),
            "invalid session directory"
        )
    } else {
        let builder = fs::DirBuilder::new();
        #[cfg(unix)]
        let builder = {
            use std::os::unix::fs::DirBuilderExt;
            let mut private = builder;
            private.mode(0o700);
            private
        };
        builder
            .create(&dir)
            .context("session already exists or unavailable")?;
    }
    let statepath = dir.join("identity");
    let lock = state(&statepath, &id, pw, o.resume)?;
    let data = dir.join("payload.zyl");
    let ready = dir.join("ready.zyl");
    let mut reused = 0;
    if !ready.try_exists()? {
        ensure!(!first.try_exists()?, "destination exists");
        if o.resume {
            let prev = if data.try_exists()? {
                Some(Replay::open(regular(&data)?, pw, wide)?)
            } else {
                None
            };
            let mut staged = tempfile::NamedTempFile::new_in(scratch)?;
            reused = snapshot(source, staged.as_file_mut(), o, pw, prev, wide)?;
            staged.persist_noclobber(&ready)?;
        } else {
            let mut f = File::create_new(&data)?;
            let result = snapshot(source, &mut f, o, pw, None, wide);
            drop(f);
            // При штатной ошибке нового задания удаляем только два созданных файла.
            // Прерванный процесс и повторное открытие сохраняют журнал.
            if let Err(error) = result {
                fs::remove_file(&data)?;
                drop(lock);
                fs::remove_file(&statepath)?;
                fs::remove_dir(&dir)?;
                return Err(error);
            }
            crate::publish::directory(&data, &ready, false, false)?;
        }
    } else {
        ensure!(o.resume, "unexpected ready file")
    }
    if o.verify || o.resume || o.parity.is_some() {
        let f = regular(&ready)?;
        let reader: Box<dyn Read> = if let Some(pass) = pw {
            seal::open(f, pass)?
        } else {
            Box::new(f)
        };
        crate::unpack::read(reader, None, false)?;
    }
    crate::control::checkpoint()?;
    crate::commit::commit(&ready, &dest, scratch, o, pw)?;
    if ready.try_exists()? {
        fs::remove_file(&ready)?
    }
    if data.try_exists()? {
        fs::remove_file(&data)?;
    }
    drop(lock);
    fs::remove_file(&statepath)?;
    fs::remove_dir(dir)?;
    Ok(reused)
}

fn validate(o: Options, pw: Option<&[u8]>) -> Result<()> {
    let invalid = || std::io::Error::from(std::io::ErrorKind::InvalidInput);
    ensure!(
        (0..=9).contains(&o.level)
            && (!(o.dense || o.solid) || o.level > 0)
            && (!o.binary || (o.solid && o.level == 9))
            && o.parity.is_none_or(|p| (1..=4).contains(&p)),
        invalid()
    );
    ensure!(
        o.volume == 0 || (1024..=1 << 50).contains(&o.volume),
        invalid()
    );
    ensure!(pw.is_none_or(|p| (1..=4096).contains(&p.len())), invalid());
    Ok(())
}
