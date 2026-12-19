//! Построение двух каталогов ISO 9660 и Joliet. Деревья ссылаются
//! на общие данные файлов, поэтому содержимое записывается только один раз.
use anyhow::{Context, Result, ensure};
use byteorder::{BigEndian as Be, ByteOrder, LittleEndian as Le};
use std::{
    collections::HashMap,
    fs::{self, File, Metadata},
    io::{self, Write},
    path::{Path, PathBuf},
};
use time::OffsetDateTime;

const BLOCK: usize = 2048;
const EXTENT: u64 = 0xfffff800;
struct Node {
    path: PathBuf,
    meta: Metadata,
    parent: usize,
    names: [Vec<u8>; 2],
    children: Vec<usize>,
    sector: [u32; 2],
    size: [u64; 2],
}
impl Node {
    fn new(path: PathBuf, parent: usize, names: [Vec<u8>; 2], meta: Metadata) -> Self {
        let length = if meta.is_file() { meta.len() } else { 0 };
        Self {
            path,
            meta,
            parent,
            names,
            children: Vec::new(),
            sector: [0; 2],
            size: [length; 2],
        }
    }
}
fn names(name: &str, dir: bool, used: &mut HashMap<String, usize>) -> Result<[Vec<u8>; 2]> {
    crate::validate(name)?;
    ensure!(
        name.chars().count() <= 103 && name.chars().all(|c| c.len_utf16() == 1),
        "not representable in Joliet: {name}"
    );
    let mut unicode: Vec<u8> = name.encode_utf16().flat_map(u16::to_be_bytes).collect();
    if name.ends_with(";1") {
        unicode.extend([0, b';', 0, b'1'])
    }
    let mut ascii: String = name
        .to_uppercase()
        .chars()
        .take(28)
        .map(|c| {
            if c.is_ascii_alphanumeric() || c == '.' {
                c
            } else {
                '_'
            }
        })
        .collect();
    let base = ascii.clone();
    let mut n = used.get(&base).copied().unwrap_or(1);
    while used.contains_key(&ascii) {
        let suffix = format!("_{n}");
        ascii = format!("{}{suffix}", &base[..base.len().min(28 - suffix.len())]);
        n += 1;
    }
    used.insert(base, n);
    used.entry(ascii.clone()).or_insert(1);
    if !dir {
        ascii.push_str(";1")
    }
    Ok([ascii.into_bytes(), unicode])
}
fn scan(src: &Path) -> Result<Vec<Node>> {
    let meta = src.symlink_metadata()?;
    let mut nodes = vec![Node::new(src.into(), 0, [vec![0], vec![0]], meta)];
    let mut index = 0;
    while index < nodes.len() {
        crate::control::checkpoint()?;
        let dir = &nodes[index];
        let files = if index == 0 && dir.meta.is_file() {
            vec![src.to_owned()]
        } else if dir.meta.is_dir() {
            let mut paths = fs::read_dir(&dir.path)?
                .map(|e| e.map(|e| e.path()))
                .collect::<io::Result<Vec<_>>>()?;
            paths.sort();
            paths
        } else {
            index += 1;
            continue;
        };
        let mut used = HashMap::new();
        for path in files {
            let meta = path.symlink_metadata()?;
            ensure!(meta.is_file() || meta.is_dir(), "unsupported image source");
            let id = names(
                path.file_name()
                    .and_then(|s| s.to_str())
                    .context("invalid filename")?,
                meta.is_dir(),
                &mut used,
            )?;
            let child = nodes.len();
            nodes[index].children.push(child);
            nodes.push(Node::new(path, index, id, meta));
        }
        index += 1;
    }
    Ok(nodes)
}

fn both(p: &mut [u8], n: u32) {
    Le::write_u32(p, n);
    Be::write_u32(&mut p[4..], n)
}
fn short(p: &mut [u8], n: u16) {
    Le::write_u16(p, n);
    Be::write_u16(&mut p[2..], n)
}
fn record(
    out: &mut Vec<u8>,
    item: &Node,
    id: &[u8],
    sector: u32,
    length: u32,
    flags: u8,
) -> Result<()> {
    let n = (33 + id.len()).next_multiple_of(2);
    if out.len() % BLOCK + n > BLOCK {
        out.resize(out.len().next_multiple_of(BLOCK), 0)
    }
    let start = out.len();
    out.resize(start + n, 0);
    let p = &mut out[start..];
    p[0] = n.try_into()?;
    both(&mut p[2..], sector);
    both(&mut p[10..], length);
    let t = OffsetDateTime::from(item.meta.modified()?);
    p[18..24].copy_from_slice(&[
        (t.year().clamp(1900, 2155) - 1900) as u8,
        t.month() as u8,
        t.day(),
        t.hour(),
        t.minute(),
        t.second(),
    ]);
    p[25] = flags;
    short(&mut p[28..], 1);
    p[32] = id.len() as u8;
    p[33..33 + id.len()].copy_from_slice(id);
    Ok(())
}
fn directory(nodes: &[Node], index: usize, tree: usize) -> Result<Vec<u8>> {
    let mut out = Vec::new();
    let node = &nodes[index];
    for (i, key) in [index, node.parent].into_iter().enumerate() {
        let d = &nodes[key];
        record(
            &mut out,
            d,
            &[i as u8],
            d.sector[tree],
            d.size[tree].try_into()?,
            2,
        )?;
    }
    let mut sorted = node.children.clone();
    sorted.sort_unstable_by_key(|&k| &nodes[k].names[tree]);
    for k in sorted {
        let e = &nodes[k];
        let mut loc = e.sector[tree];
        let mut size = e.size[tree];
        while size > EXTENT {
            record(&mut out, e, &e.names[tree], loc, EXTENT as u32, 128)?;
            size -= EXTENT;
            loc = loc
                .checked_add((EXTENT / BLOCK as u64) as u32)
                .context("extent overflow")?;
        }
        record(
            &mut out,
            e,
            &e.names[tree],
            loc,
            size.try_into()?,
            if e.meta.is_dir() { 2 } else { 0 },
        )?;
    }
    out.resize(out.len().next_multiple_of(BLOCK), 0);
    Ok(out)
}
struct Table {
    dirs: Vec<usize>,
    start: u32,
    length: u32,
}
fn reserve(at: &mut u32, size: u64) -> Result<u32> {
    let start = *at;
    *at = start
        .checked_add(size.div_ceil(BLOCK as u64).try_into()?)
        .context("image too large")?;
    Ok(start)
}
fn layout(nodes: &mut [Node], tree: usize, at: &mut u32) -> Result<Table> {
    let mut dirs = vec![0usize];
    let mut i = 0;
    let mut len = 0;
    while i < dirs.len() {
        ensure!(dirs.len() <= 65535, "too many directories");
        let dir = &nodes[dirs[i]];
        len += 8 + dir.names[tree].len().next_multiple_of(2);
        let mut children = dir
            .children
            .iter()
            .copied()
            .filter(|&n| nodes[n].meta.is_dir())
            .collect::<Vec<_>>();
        children.sort_unstable_by_key(|&k| &nodes[k].names[tree]);
        dirs.extend(children);
        i += 1;
    }
    let start = reserve(at, len as u64)?;
    reserve(at, len as u64)?;
    for &i in &dirs {
        let size = directory(nodes, i, tree)?.len() as u64;
        nodes[i].size[tree] = size;
        nodes[i].sector[tree] = reserve(at, size)?;
    }
    Ok(Table {
        dirs,
        start,
        length: len.try_into()?,
    })
}
fn table<B: ByteOrder>(nodes: &[Node], tree: usize, t: &Table) -> Vec<u8> {
    let mut data = vec![0; (t.length as usize).next_multiple_of(BLOCK)];
    let mut pos = 0;
    let mut ids = HashMap::new();
    for (number, &i) in t.dirs.iter().enumerate() {
        ids.insert(i, (number + 1) as u16);
        let d = &nodes[i];
        let name = &d.names[tree];
        let p = &mut data[pos..];
        p[0] = name.len() as u8;
        B::write_u32(&mut p[2..], d.sector[tree]);
        B::write_u16(&mut p[6..], ids[&d.parent]);
        p[8..8 + name.len()].copy_from_slice(name);
        pos += 8 + name.len().next_multiple_of(2);
    }
    data
}
fn descriptor(root: &Node, tree: usize, t: &Table, count: u32) -> Result<[u8; BLOCK]> {
    let mut p = [0; BLOCK];
    p[0] = tree as u8 + 1;
    p[1..7].copy_from_slice(b"CD001\x01");
    p[8..72].fill(b' ');
    if tree == 0 {
        p[40..43].copy_from_slice(b"ZYL")
    } else {
        for x in (8..72).step_by(2) {
            p[x] = 0
        }
        p[40..46].copy_from_slice(b"\0Z\0Y\0L");
        p[88..91].copy_from_slice(b"%/E")
    }
    both(&mut p[80..], count);
    short(&mut p[120..], 1);
    short(&mut p[124..], 1);
    short(&mut p[128..], BLOCK as u16);
    both(&mut p[132..], t.length);
    Le::write_u32(&mut p[140..], t.start);
    Be::write_u32(&mut p[148..], t.start + t.length.div_ceil(BLOCK as u32));
    let mut row = Vec::new();
    record(
        &mut row,
        root,
        &[0],
        root.sector[tree],
        root.size[tree].try_into()?,
        2,
    )?;
    p[156..190].copy_from_slice(&row);
    for i in [813, 830, 847, 864] {
        p[i..i + 16].fill(b'0')
    }
    p[881] = 1;
    Ok(p)
}
pub(super) fn write(src: &Path, out: &mut impl Write) -> Result<()> {
    let mut nodes = scan(src)?;
    let mut at = 19;
    let tables = [
        layout(&mut nodes, 0, &mut at)?,
        layout(&mut nodes, 1, &mut at)?,
    ];
    for node in nodes.iter_mut().skip(1).filter(|n| n.meta.is_file()) {
        node.sector = [reserve(&mut at, node.meta.len())?; 2]
    }
    out.write_all(&[0; 16 * BLOCK])?;
    for (tree, t) in tables.iter().enumerate() {
        out.write_all(&descriptor(&nodes[0], tree, t, at)?)?
    }
    let mut end = [0; BLOCK];
    end[..7].copy_from_slice(b"\xffCD001\x01");
    out.write_all(&end)?;
    for (tree, t) in tables.iter().enumerate() {
        out.write_all(&table::<Le>(&nodes, tree, t))?;
        out.write_all(&table::<Be>(&nodes, tree, t))?;
        for &i in &t.dirs {
            out.write_all(&directory(&nodes, i, tree)?)?
        }
    }
    for node in nodes.iter().skip(1).filter(|n| n.meta.is_file()) {
        crate::control::checkpoint()?;
        let mut file = File::open(&node.path)?;
        ensure!(
            io::copy(&mut file, out)? == node.meta.len()
                && file.metadata()?.modified()? == node.meta.modified()?,
            "input changed"
        );
        out.write_all(&[0; BLOCK][..(BLOCK - node.meta.len() as usize % BLOCK) % BLOCK])?;
        crate::progress::report(&node.path.to_string_lossy(), node.meta.len());
    }
    Ok(())
}
