//! Обход дерева и потоковая запись блоков. Порядок архива не зависит от порядка выполнения потоков.
mod adaptive;
#[cfg(windows)]
mod small;
mod solid;
mod window;
use crate::dedup::Anchor;
use crate::{
    MAGIC,
    blocks::{BLOCK, encode},
    index::Index,
    validate,
};
use anyhow::{Context, Result, ensure};
use filetime::FileTime;
use std::sync::Arc;
use std::{
    collections::VecDeque,
    sync::mpsc::{self, Receiver},
};
pub(crate) type Packet = ([u8; 9], Vec<u8>, [u8; 32]);
use sha2_fast::{Digest, Sha256};
use std::{
    fs::{self, File},
    io::{self, BufWriter, Write},
    path::Path,
};
#[derive(Default, Clone, Copy)]
pub(crate) struct Profile {
    pub legacy: bool,
    pub dense: bool,
    pub solid: bool,
    pub binary: bool,
    pub wide: bool,
}
pub(crate) struct Writer<'a> {
    replay: Option<crate::replay::Replay>,
    reused: usize,
    profile: Profile,
    number: usize,
    anchor: Option<Arc<Anchor>>,
    window: window::Window,
    out: BufWriter<&'a mut dyn Write>,
    hash: Sha256,
    index: Index,
    level: i32,
    pos: u64,
    layout: solid::Layout,
    current: Vec<u8>,
    batch: VecDeque<Receiver<Result<Packet>>>,
}
impl Writer<'_> {
    fn raw(&mut self, data: &[u8]) -> Result<()> {
        self.out.write_all(data)?;
        self.hash.update(data);
        Ok(())
    }
    fn submit(&mut self, buf: Vec<u8>) -> Result<()> {
        crate::control::checkpoint()?;
        let slots = rayon::current_num_threads().clamp(
            3,
            if self.level > 7 && !self.profile.solid {
                4
            } else {
                16
            },
        );
        if self.batch.len() > slots {
            self.receive()?
        }
        let (tx, rx) = mpsc::sync_channel(1);
        self.batch.push_back(rx);
        let level = self.level;
        let profile = self.profile;
        let dense = profile.dense && level > 0;
        let base = if profile.wide {
            if self.number.is_multiple_of(crate::blocks::GROUP) {
                self.window.reset();
            }
            None
        } else if self.number.is_multiple_of(8) {
            self.anchor = if !profile.legacy && level > 0 && buf.len() == BLOCK {
                Some(Arc::new(Anchor::new(&buf, profile.solid)))
            } else {
                None
            };
            None
        } else {
            self.anchor.clone()
        };
        self.number += 1;
        let layout = std::mem::take(&mut self.layout);
        if let Some(reader) = &mut self.replay
            && let Some(packet) = reader.packet(
                &buf,
                if profile.wide {
                    self.window.bytes()
                } else {
                    base.as_ref().map_or(&[], |a| a.bytes())
                },
            )?
        {
            if profile.wide {
                self.window.scan(&buf);
            }
            self.reused += 1;
            tx.send(Ok(packet))
                .map_err(|_| io::Error::other("lost checkpoint receiver"))?;
            return Ok(());
        }
        let mut plan = if profile.wide {
            self.window.scan(&buf)
        } else {
            None
        };
        let compress = move || {
            let result = (|| -> Result<Packet> {
                let size = buf.len() as u32;
                // Для регулярных строк кодируем разности столбцов сразу:
                // не запускаем ещё три поиска по тем же данным.
                let records = if dense && !profile.binary && !profile.solid {
                    crate::dense::records::candidate(&buf, level)?
                } else {
                    None
                };
                let mut columns = if records.is_none() {
                    layout.candidate(&buf, level, profile.solid)?
                } else {
                    None
                };
                let direct = columns.take_if(|c| !dense && !profile.binary && c.decisive);
                let (codec, data) = if let Some(bytes) = records.or_else(|| direct.map(|c| c.bytes))
                {
                    (5, bytes)
                } else {
                    let trial = if dense || profile.binary || level < 5 || columns.is_some() {
                        None
                    } else {
                        adaptive::classify(&buf)
                    };
                    let text = matches!(trial, Some(adaptive::Strategy::Text));
                    let machine = matches!(trial, Some(adaptive::Strategy::Machine));
                    // Для обычного текста кодируем один раз. Если имеются ссылки,
                    // сравниваем их с несоставным блоком того же уровня.
                    let search_level = if text {
                        level.max(8)
                    } else if cfg!(feature = "alternate-codecs") && machine && level == 5 {
                        // Основной поиск идёт по нормализованным адресам x86.
                        // Для конкурирующего исходного блока достаточно быстрой пробы.
                        1
                    } else {
                        level
                    };
                    let alternate = (dense || profile.binary || machine).then(|| buf.clone());
                    // На малом числе потоков не сжимаем весь блок повторно,
                    // когда словарь уже заменил значительную часть его данных.
                    let compact = if rayon::current_num_threads() <= 4
                        && plan.as_ref().is_some_and(|p| p.useful(buf.len()))
                    {
                        plan.take().map(|p| p.encode(level)).transpose()?
                    } else {
                        None
                    };
                    let mut best = match (base, compact) {
                        (_, Some(packed)) if packed.len() < buf.len() => (6, packed),
                        (Some(a), _) => a.compress(buf, search_level, text)?,
                        _ => encode(buf, search_level)?,
                    };
                    if let Some(bytes) = columns.map(|c| c.bytes)
                        && bytes.len() < best.1.len()
                    {
                        best = (5, bytes);
                    }
                    if let Some(data) = alternate {
                        if profile.binary
                            && (!profile.wide
                                || rayon::current_num_threads() > 4
                                || crate::binary::likely_table(&data))
                            && let Some(bytes) = crate::binary::candidate(&data, level)?
                            && bytes.len() < best.1.len()
                        {
                            best = (5, bytes)
                        }
                        if dense {
                            best = crate::dense::choose(data, level, best)?
                        } else if profile.binary || machine {
                            best = crate::dense::machine(data, level, best)?
                        }
                    }
                    best
                };
                let (codec, data) = if let Some(plan) = plan {
                    let packed = plan.encode(level)?;
                    if packed.len() < data.len() {
                        (6, packed)
                    } else {
                        (codec, data)
                    }
                } else {
                    (codec, data)
                };
                let mut h = [0; 9];
                h[..4].copy_from_slice(&size.to_le_bytes());
                h[4..8].copy_from_slice(&(data.len() as u32).to_le_bytes());
                h[8] = codec;
                let digest = Sha256::digest(&data);
                Ok((h, data, digest.into()))
            })();
            let _ = tx.send(result);
        };
        // При вызове из однопоточного пула нельзя ждать задачу на том же рабочем потоке.
        if rayon::current_thread_index().is_some() {
            compress()
        } else {
            rayon::spawn(compress)
        }
        Ok(())
    }
    fn receive(&mut self) -> Result<()> {
        let (h, data, digest) = self.batch.pop_front().context("missing job")?.recv()??;
        self.index.frame(&h, &digest)?;
        self.raw(&h)?;
        self.raw(&data)
    }
}
impl Write for Writer<'_> {
    fn write(&mut self, data: &[u8]) -> io::Result<usize> {
        let n = (BLOCK - self.current.len()).min(data.len());
        self.current.extend(&data[..n]);
        self.pos += n as u64;
        if self.current.len() == BLOCK {
            let block = std::mem::replace(&mut self.current, Vec::with_capacity(BLOCK));
            self.submit(block).map_err(io::Error::other)?;
        }
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        self.out.flush()
    }
}
pub(crate) fn walk(
    src: &Path,
    visit: &mut impl FnMut(&Path, &str, &fs::Metadata, bool) -> Result<()>,
) -> Result<()> {
    walk_inner(src, false, 0, visit)
}
pub(crate) fn walk_container(
    src: &Path,
    visit: &mut impl FnMut(&Path, &str, &fs::Metadata, bool) -> Result<()>,
) -> Result<()> {
    walk_container_cached(src, 65536, visit)
}

/// Передаёт метаданные из обхода Windows для файлов, размер и время
/// которых писатель повторно проверит по дескриптору после чтения.
pub(crate) fn walk_container_cached(
    src: &Path,
    cache_limit: u64,
    visit: &mut impl FnMut(&Path, &str, &fs::Metadata, bool) -> Result<()>,
) -> Result<()> {
    walk_inner(src, true, cache_limit, &mut |p, n, m, end| {
        #[cfg(windows)]
        {
            use std::os::windows::fs::MetadataExt;
            use windows_sys::Win32::Storage::FileSystem::FILE_ATTRIBUTE_REPARSE_POINT;
            ensure!(
                m.is_symlink()
                    || m.is_file()
                    || m.file_attributes() & FILE_ATTRIBUTE_REPARSE_POINT == 0
                    || fs::read_link(p)
                        .is_err_and(|err| err.kind() == std::io::ErrorKind::InvalidInput),
                "unsupported reparse point"
            );
        }
        ensure!(
            m.is_file() || m.is_dir() || m.is_symlink(),
            "unsupported special file"
        );
        visit(p, n, m, end)
    })
}
pub(crate) fn walk_snapshot(
    src: &Path,
    visit: &mut impl FnMut(&Path, &str, &fs::Metadata, bool) -> Result<()>,
) -> Result<()> {
    walk_inner(src, true, 65536, visit)
}
fn walk_inner(
    src: &Path,
    special: bool,
    cache_limit: u64,
    visit: &mut impl FnMut(&Path, &str, &fs::Metadata, bool) -> Result<()>,
) -> Result<()> {
    let mut stack = vec![(src.to_owned(), String::new(), false, 0usize, None)];
    while let Some((path, rel, up, depth, cached)) = stack.pop() {
        crate::control::checkpoint()?;
        let meta = match cached {
            Some(m) => m,
            None => fs::symlink_metadata(&path)?,
        };
        ensure!(
            special || meta.is_dir() || meta.is_file(),
            "unsupported input {}",
            path.display()
        );
        let name = if rel.is_empty() && !meta.is_dir() {
            path.file_name()
                .and_then(|s| s.to_str())
                .context("invalid name")?
                .to_owned()
        } else {
            rel
        };
        if !name.is_empty() {
            if !up && meta.is_file() {
                crate::progress::report(&name, meta.len())
            }
            validate(name.rsplit('/').next().unwrap_or_default())?;
            ensure!(depth <= 512 && name.len() <= 65535);
            visit(&path, &name, &meta, up)?;
        }
        if !up && meta.is_dir() {
            let mut children = fs::read_dir(&path)?
                .map(|e| -> Result<_> {
                    let e = e?;
                    let s = e
                        .file_name()
                        .into_string()
                        .map_err(|_| anyhow::anyhow!("non UTF-8 path"))?;
                    Ok((
                        e.path(),
                        if name.is_empty() {
                            s
                        } else {
                            format!("{name}/{s}")
                        },
                        false,
                        depth + 1,
                        // FindFirstFile уже вернул эти данные. Для коротких файлов
                        // перед записью повторно проверяем открытый дескриптор.
                        if cfg!(windows) && special && e.file_type()?.is_file() {
                            let m = e.metadata()?;
                            (m.len() <= cache_limit).then_some(m)
                        } else {
                            None
                        },
                    ))
                })
                .collect::<Result<Vec<_>>>()?;
            children.sort_unstable_by(|a, b| b.1.cmp(&a.1));
            if !name.is_empty() {
                stack.push((path, name, true, depth, None))
            }
            stack.extend(children);
        }
    }
    Ok(())
}
fn stamp(w: &mut impl Write, t: FileTime) -> Result<()> {
    w.write_all(&t.unix_seconds().to_le_bytes())?;
    w.write_all(&t.nanoseconds().to_le_bytes())?;
    Ok(())
}
fn header_runs(
    w: &mut Writer,
    path: &str,
    m: &fs::Metadata,
    runs: Option<&[(u64, u64)]>,
    kind: u8,
    target: Option<&str>,
    attrs: &[u8],
) -> Result<()> {
    let name = path.rsplit('/').next().context("invalid path")?;
    let time = FileTime::from(m.modified()?);
    let size = if let Some(target) = target {
        ensure!(target.len() <= 65535);
        target.len() as u64
    } else if m.is_dir() {
        0
    } else {
        m.len()
    };
    #[cfg(unix)]
    let (mode, uid, gid) = {
        use std::os::unix::fs::MetadataExt;
        ((m.mode() & 0o777) as u16, m.uid(), m.gid())
    };
    #[cfg(windows)]
    let (mode, uid, gid) = (
        if m.is_dir() {
            0o755u16
        } else if m.permissions().readonly() {
            0o444
        } else {
            0o644
        },
        0u32,
        0u32,
    );
    if w.profile.legacy {
        ensure!(
            kind <= 2 && name.len() <= 255 && path.len() <= 4096,
            "unsupported compact record"
        );
        let stamp =
            i128::from(time.unix_seconds()) * 1_000_000_000 + i128::from(time.nanoseconds());
        if !m.is_dir() {
            w.mark(path)?
        }
        w.write_all(&[kind])?;
        w.write_all(&size.to_le_bytes())?;
        w.write_all(&i64::try_from(stamp)?.to_le_bytes())?;
        w.write_all(&mode.to_le_bytes())?;
        w.write_all(&(name.len() as u16).to_le_bytes())?;
        w.write_all(name.as_bytes())?;
        return Ok(());
    }
    if !m.is_dir() {
        w.index.file(path, w.pos)?;
        if w.level > 0 && runs.is_none() && target.is_none() && m.is_file() {
            // 25 байт заголовка, длина расширения и 41 байт метаданных.
            w.layout.record(
                w.current.len(),
                25 + name.len() + 4 + 41 + attrs.len(),
                size,
            );
        }
    }
    w.write_all(&[kind])?;
    w.write_all(&size.to_le_bytes())?;
    w.write_all(&time.unix_seconds().to_le_bytes())?;
    w.write_all(&mode.to_le_bytes())?;
    w.write_all(&(name.len() as u16).to_le_bytes())?;
    w.write_all(&time.nanoseconds().to_le_bytes())?;
    w.write_all(name.as_bytes())?;
    if let Some(target) = target {
        w.write_all(target.as_bytes())?;
        return Ok(());
    }
    let count = runs.map_or(0, |r| r.len() as u32 + 1);
    let length = 41u32 + 16 * count.saturating_sub(1) + attrs.len() as u32;
    ensure!(length <= (16 << 20) - 4);
    w.write_all(&length.to_le_bytes())?;
    w.write_all(&[if cfg!(windows) {
        3
    } else if cfg!(target_os = "macos") {
        2
    } else {
        1
    }])?;
    w.write_all(&uid.to_le_bytes())?;
    w.write_all(&gid.to_le_bytes())?;
    #[cfg(windows)]
    let flags = {
        use std::os::windows::fs::MetadataExt;
        m.file_attributes()
    };
    #[cfg(target_os = "macos")]
    let flags = std::os::macos::fs::MetadataExt::st_flags(m);
    #[cfg(all(unix, not(target_os = "macos")))]
    let flags = 0u32;
    w.write_all(&flags.to_le_bytes())?;
    stamp(w, FileTime::from(m.accessed()?))?;
    stamp(w, m.created().map(FileTime::from).unwrap_or(time))?;
    w.write_all(&count.to_le_bytes())?;
    for &(start, len) in runs.unwrap_or_default() {
        w.write_all(&start.to_le_bytes())?;
        w.write_all(&len.to_le_bytes())?;
    }
    w.write_all(attrs)?;
    Ok(())
}
pub(crate) fn write(src: &Path, out: &mut dyn Write, level: i32, dense: bool) -> Result<()> {
    write_replay(
        src,
        out,
        level,
        Profile {
            dense,
            ..Default::default()
        },
        None,
    )
    .map(|_| ())
}
pub(crate) fn write_replay(
    src: &Path,
    out: &mut dyn Write,
    level: i32,
    profile: Profile,
    replay: Option<crate::replay::Replay>,
) -> Result<usize> {
    stream_inner(out, level, profile, replay, |w| {
        let mut snapshot = Snapshot::default();
        #[cfg(windows)]
        let mut batch = small::Batch::default();
        walk_snapshot(src, &mut |path, name, m, up| {
            #[cfg(windows)]
            {
                let queued = !up && batch.push(path, name, m);
                if !queued || batch.full() {
                    batch.flush(w, &mut snapshot.links, &mut snapshot.cache)?;
                }
                if queued {
                    return Ok(());
                }
            }
            if up {
                w.write_all(&[3])?;
                return Ok(());
            }
            snapshot.append(w, path, name, m)
        })?;
        #[cfg(windows)]
        batch.flush(w, &mut snapshot.links, &mut snapshot.cache)?;
        Ok(())
    })
}
impl Writer<'_> {
    pub(crate) fn mark(&mut self, name: &str) -> Result<()> {
        self.index.file(name, self.pos)
    }
}
pub(crate) fn stream(
    out: &mut dyn Write,
    level: i32,
    dense: bool,
    emit: impl FnOnce(&mut Writer) -> Result<()>,
) -> Result<()> {
    stream_inner(
        out,
        level,
        Profile {
            dense,
            ..Default::default()
        },
        None,
        emit,
    )
    .map(|_| ())
}
pub(crate) fn stream_inner(
    out: &mut dyn Write,
    level: i32,
    profile: Profile,
    replay: Option<crate::replay::Replay>,
    emit: impl FnOnce(&mut Writer) -> Result<()>,
) -> Result<usize> {
    let mut w = Writer {
        replay,
        reused: 0,
        profile,
        anchor: None,
        window: window::Window::default(),
        number: 0,
        out: BufWriter::new(out),
        hash: Sha256::new(),
        index: Index::default(),
        level,
        pos: 0,
        layout: solid::Layout::default(),
        current: Vec::with_capacity(BLOCK),
        batch: VecDeque::new(),
    };
    let mut magic = *MAGIC;
    if profile.wide {
        magic[5] = crate::blocks::WIDE;
    } else if profile.legacy {
        magic[5] = 4;
    }
    w.raw(&magic)?;
    emit(&mut w)?;
    w.write_all(&[0])?;
    if !w.current.is_empty() {
        let last = std::mem::take(&mut w.current);
        w.submit(last)?
    }
    while !w.batch.is_empty() {
        w.receive()?
    }
    w.raw(&[0; 9])?;
    let tail = std::mem::take(&mut w.index).finish(level > 0 && !profile.legacy)?;
    w.raw(&tail)?;
    w.out.write_all(&w.hash.finalize())?;
    w.out.flush()?;
    Ok(w.reused)
}

/// Общий путь записи исходных объектов при создании и редактировании снимка.
/// Кэш прав, таблица жёстких ссылок и буфер принадлежат одной операции.
pub(crate) struct Snapshot {
    links: crate::links::Sources,
    #[cfg(windows)]
    cache: crate::ntfs::Cache,
    buffer: Vec<u8>,
}
impl Default for Snapshot {
    fn default() -> Self {
        Self {
            links: Default::default(),
            #[cfg(windows)]
            cache: Default::default(),
            buffer: vec![0; 128 * 1024],
        }
    }
}
impl Snapshot {
    /// Добавляет файл или открывает каталог. Закрытие каталога задаёт обход дерева.
    pub(crate) fn append(
        &mut self,
        w: &mut Writer,
        path: &Path,
        name: &str,
        m: &fs::Metadata,
    ) -> Result<()> {
        if m.is_dir() {
            #[cfg(unix)]
            let attrs = crate::xattrs::capture(&File::open(path)?)?;
            #[cfg(windows)]
            let attrs = self.cache.capture(path, None)?;
            header_runs(w, name, m, None, 2, None, &attrs)?
        } else if !m.is_file() {
            let (kind, target) = crate::links::special(path, m)?;
            header_runs(w, name, m, None, kind, Some(&target), &[])?;
        } else {
            let mut opts = File::options();
            opts.read(true);
            #[cfg(unix)]
            {
                use std::os::unix::fs::OpenOptionsExt;
                opts.custom_flags(libc::O_NOFOLLOW | libc::O_NONBLOCK);
            }
            let mut f = opts.open(path)?;
            let (kind, target) = self.links.classify(&f, m, name)?;
            if target.is_some() {
                return header_runs(w, name, m, None, kind, target, &[]);
            }
            use std::io::{Read, Seek, SeekFrom};
            let runs = if w.profile.legacy {
                None
            } else {
                crate::sparse::ranges(&f, m)?
            };
            #[cfg(unix)]
            let attrs = crate::xattrs::capture(&f)?;
            #[cfg(windows)]
            let attrs = self.cache.capture(path, Some(&f))?;
            header_runs(w, name, m, runs.as_deref(), kind, None, &attrs)?;
            for &(start, mut left) in runs.as_deref().unwrap_or(&[(0, m.len())]) {
                if runs.is_some() {
                    f.seek(SeekFrom::Start(start))?;
                }

                while left > 0 {
                    let n = left.min(self.buffer.len() as u64) as usize;
                    f.read_exact(&mut self.buffer[..n])?;
                    w.write_all(&self.buffer[..n])?;
                    left -= n as u64;
                }
            }
            let after = f.metadata()?;
            ensure!(
                after.len() == m.len() && after.modified()? == m.modified()?,
                "input changed: {name}"
            )
        }

        Ok(())
    }
}
