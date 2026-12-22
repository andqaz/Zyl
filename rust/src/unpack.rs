//! Декодирование дерева и разреженных диапазонов в изолированной папке.
use crate::output::{self, Action, Output};
use crate::{frames::Frames, validate};
use anyhow::{Context, Result, ensure};
use byteorder::{LittleEndian as Le, ReadBytesExt};
use std::time::{Duration, SystemTime, UNIX_EPOCH};
use std::{
    io::{Read, Write},
    path::Path,
};
pub(crate) fn metadata(
    f: &mut impl Read,
    version: u8,
    size: u64,
    dir: bool,
) -> Result<Vec<(u64, u64)>> {
    Ok(parse_metadata(f, version, size, dir)?.runs)
}
struct Metadata {
    runs: Vec<(u64, u64)>,
    raw: Vec<u8>,
}
fn parse_metadata(f: &mut impl Read, version: u8, size: u64, dir: bool) -> Result<Metadata> {
    if version < 12 {
        return Ok(Metadata {
            runs: vec![(0, size)],
            raw: vec![],
        });
    }
    let len = f.read_u32::<Le>()? as usize;
    ensure!((41..=(16 << 20) - 4).contains(&len));
    let mut b = vec![0; len];
    f.read_exact(&mut b)?;
    ensure!((1..=3).contains(&b[0]));
    let mut r = &b[13..];
    for _ in 0..2 {
        r.read_i64::<Le>()?;
        ensure!(r.read_u32::<Le>()? < 1_000_000_000)
    }
    let count = r.read_u32::<Le>()? as usize;
    let mut runs = vec![];
    let mut end = 0;
    if count == 0 {
        runs.push((0, size))
    } else {
        ensure!(!dir && count - 1 <= crate::sparse::MAX_RUNS && count - 1 <= r.len() / 16);
        for _ in 1..count {
            let at = r.read_u64::<Le>()?;
            let len = r.read_u64::<Le>()?;
            ensure!(at >= end && at <= size && len > 0 && len <= size - at);
            runs.push((at, len));
            end = at + len
        }
    }
    let mut keys = std::collections::HashSet::new();
    while !r.is_empty() {
        let k = r.read_u16::<Le>()? as usize;
        let v = r.read_u32::<Le>()? as usize;
        ensure!(
            keys.len() < 4096 && k > 0 && k <= r.len() && v <= r.len() - k && keys.insert(&r[..k])
        );
        r = &r[k + v..]
    }
    Ok(Metadata { runs, raw: b })
}
/// Читает архив без исходного пути. Зашифрованный поток требует доступа
/// к завершающей метке, на диске временно сохраняется только шифротекст.
pub fn read_stream(
    mut file: Box<dyn Read>,
    dest: Option<&Path>,
    list: bool,
    password: Option<&[u8]>,
) -> Result<()> {
    if let Some(pass) = password {
        let mut temp = tempfile::tempfile()?;
        std::io::copy(&mut file, &mut temp)?;
        std::io::Seek::rewind(&mut temp)?;
        file = crate::seal::open(temp, pass)?;
    }
    if let Some(dest) = dest {
        ensure!(!dest.try_exists()?);
        let workspace = crate::workspace::Workspace::start(crate::parent(dest)?)?;
        let tmp = tempfile::tempdir_in(workspace.path())?;
        read(file, Some(tmp.path()), false)?;
        crate::publish::directory(tmp.path(), dest, false, false)?;
        Ok(())
    } else {
        read(file, None, list)
    }
}
pub(crate) fn read(file: Box<dyn Read>, root: Option<&Path>, list: bool) -> Result<()> {
    visit(file, root, |path, size, dir, _, _| {
        if list {
            println!("{size}\t{path}{}", if dir { "/" } else { "" })
        }
        Ok(true)
    })
}
pub(crate) fn visit(
    file: Box<dyn Read>,
    root: Option<&Path>,
    mut filter: impl FnMut(&str, u64, bool, SystemTime, std::ops::Range<u64>) -> Result<bool>,
) -> Result<()> {
    visit_records(file, root, |name, size, dir, time, range, _| {
        filter(name, size, dir, time, range)
    })
}
pub(crate) fn visit_records(
    file: Box<dyn Read>,
    root: Option<&Path>,
    filter: impl FnMut(&str, u64, bool, SystemTime, std::ops::Range<u64>, u8) -> Result<bool>,
) -> Result<()> {
    let mut pending = crate::links::Pending::default();
    output::run(root, |out| {
        decode(
            file,
            root,
            filter,
            out,
            &mut pending,
            &mut crate::metadata::Restore::default(),
            None,
        )
    })?;
    if let Some(root) = root {
        pending.restore(root)?
    }
    Ok(())
}
/// Извлекает снимок ZYL с явным восстановлением свойств. В переносимом
/// режиме применяются времена и права владельца без изменения владельца.
pub fn extract_metadata(
    src: &Path,
    dest: &Path,
    password: Option<&[u8]>,
    native: bool,
) -> Result<()> {
    ensure!(!dest.try_exists()?);
    let file = crate::catalog::open(src, password)?;
    let ws = crate::workspace::Workspace::start(crate::parent(dest)?)?;
    let tmp = tempfile::tempdir_in(ws.path())?;
    let root = Some(tmp.path());
    let mut pending = crate::links::Pending::default();
    let mut restore = crate::metadata::Restore::new(native);
    output::run(root, |out| {
        decode(
            file,
            root,
            |_, _, _, _, _, _| Ok(true),
            out,
            &mut pending,
            &mut restore,
            None,
        )
    })?;
    pending.restore(tmp.path())?;
    restore.finish(tmp.path())?;
    crate::publish::directory(tmp.path(), dest, false, false)?;
    Ok(())
}
pub(crate) fn transcode(file: Box<dyn Read>, sink: &mut crate::transcode::Sink) -> Result<()> {
    decode(
        file,
        None,
        |_, _, _, _, _, _| Ok(false),
        Output::discard(),
        &mut crate::links::Pending::default(),
        &mut crate::metadata::Restore::default(),
        Some(sink),
    )
}
fn decode(
    file: Box<dyn Read>,
    root: Option<&Path>,
    mut filter: impl FnMut(&str, u64, bool, SystemTime, std::ops::Range<u64>, u8) -> Result<bool>,
    out: Output,
    pending: &mut crate::links::Pending,
    restore: &mut crate::metadata::Restore,
    mut sink: Option<&mut crate::transcode::Sink>,
) -> Result<()> {
    let discard = Output::discard();
    let mut f = Frames::open(file)?;
    let mut stack: Vec<(String, String, Option<SystemTime>)> =
        vec![(String::new(), String::new(), None)];
    let mut budget = 1u64 << 44;
    for _ in 0..20_000_000 {
        crate::control::checkpoint()?;
        let pos = f.pos;
        let kind = f.read_u8()?;
        match kind {
            0 => {
                ensure!(stack.len() == 1);
                return f.finish();
            }
            3 => {
                ensure!(stack.len() > 1);
                if let Some(s) = &mut sink {
                    s.writer.write_all(&[3])?;
                }
                if let (Some(_), Some((path, _, Some(time)))) = (root, stack.pop()) {
                    pending.stamp(path, time)?
                }
                continue;
            }
            1 | 2 | 4..=10 => {}
            _ => anyhow::bail!("unsupported special entry {kind}"),
        }
        ensure!(kind < 4 || f.version >= 11);
        let dir = kind == 2;
        let size = f.read_u64::<Le>()?;
        let t = f.read_i64::<Le>()?;
        let mode = f.read_u16::<Le>()?;
        let n = f.read_u16::<Le>()? as usize;
        ensure!(n <= 1020 && mode <= 0o777 && (!dir || size == 0) && size <= budget);
        budget -= size;
        let time = if f.version >= 11 {
            let ns = f.read_u32::<Le>()?;
            ensure!(ns < 1_000_000_000);
            (t, ns)
        } else {
            (
                t.div_euclid(1_000_000_000),
                t.rem_euclid(1_000_000_000) as u32,
            )
        };
        let raw_time = time;
        let delta = Duration::from_secs(time.0.unsigned_abs());
        let time = if time.0 < 0 {
            UNIX_EPOCH.checked_sub(delta)
        } else {
            UNIX_EPOCH.checked_add(delta)
        }
        .and_then(|t| t.checked_add(Duration::from_nanos(time.1 as u64)))
        .ok_or_else(|| anyhow::anyhow!("invalid timestamp"))?;
        let mut b = vec![0; n];
        f.read_exact(&mut b)?;
        let name = String::from_utf8(b)?;
        validate(&name)?;
        let (parent, last, _) = stack.last_mut().expect("root");
        ensure!(name > *last, "invalid order");
        let path = if parent.is_empty() {
            name.clone()
        } else {
            format!("{parent}/{name}")
        };
        *last = name;
        ensure!(path.len() <= 65535 && stack.len() <= 513);
        let version = f.version;
        if let Some(s) = &mut sink {
            s.header(crate::transcode::Header {
                path: &path,
                kind,
                size,
                time: raw_time,
                mode,
            })?;
        }
        if kind == 10 {
            pending.primary(&path)?
        }
        if (4..=9).contains(&kind) {
            ensure!(size <= 65535);
            f.index.file(&path, pos)?;
            let mut target = vec![0; size as usize];
            f.read_exact(&mut target)?;
            if let Some(s) = &mut sink {
                s.writer.write_all(&target)?;
            }
            let include = filter(&path, 0, false, time, pos..f.pos, kind)?;
            pending.add(
                path,
                kind,
                String::from_utf8(target)?,
                include && root.is_some(),
            )?;
            continue;
        }
        let Metadata { runs, raw } = parse_metadata(&mut f, version, size, dir)?;
        if let Some(s) = &mut sink {
            s.metadata(&raw)?;
        }
        restore.save(&path, mode, time, raw)?;
        let end = f
            .pos
            .checked_add(runs.iter().map(|v| v.1).sum::<u64>())
            .context("entry overflow")?;
        crate::progress::report(&path, 0);
        let include = filter(&path, size, dir, time, pos..end, kind)?;
        let out = if include { &out } else { &discard };
        if dir {
            ensure!(stack.len() <= 512);
            if let Some(base) = root.filter(|_| include) {
                std::fs::create_dir(base.join(&path))?
            }
            stack.push((path, String::new(), include.then_some(time)));
            continue;
        }
        if f.version == 3 {
            f.index.legacy_file(&path, pos)?
        } else if f.version >= 4 {
            f.index.file(&path, pos)?
        }
        if let Some(s) = &mut sink {
            s.body(&mut f, &runs, size)?;
            continue;
        }
        if (runs.as_slice() == [(0, size)] || size == 0 && runs.is_empty())
            && out.active()
            && let Some(base) = root
            && let Some((buf, range)) = f.inline(size)
        {
            out.send(Action::Whole(base.join(&path), buf, range, time))?;
            continue;
        }
        if let Some(base) = root {
            out.send(Action::Open(base.join(&path)))?;
            #[cfg(windows)]
            if runs.as_slice() != [(0, size)] {
                out.send(Action::Sparse)?
            }
        }
        let mut end = 0;
        for (at, len) in runs {
            if at != end {
                out.send(Action::Seek(at))?
            }
            f.transfer(len, out)?;
            end = at + len;
        }
        out.send(Action::Finish((end != size).then_some(size), time))?;
    }
    anyhow::bail!("entry limit")
}
