//! Сериализация заголовков 7z. Граф BCJ2 имеет три привязки
//! и четыре упакованных входа. Остальные цепочки линейные.
use super::*;
pub(super) fn number(out: &mut Vec<u8>, v: u64) {
    let n = (0..8).find(|&k| v < 1u64 << (7 * (k + 1))).unwrap_or(8);
    out.push(if n == 8 {
        255
    } else {
        ((255u16 << (8 - n)) as u8) | ((v >> (8 * n)) as u8)
    });
    out.extend(&v.to_le_bytes()[..n]);
}
fn bitmap(out: &mut Vec<u8>, bits: impl Iterator<Item = bool>) {
    for (i, b) in bits.enumerate() {
        if i % 8 == 0 {
            out.push(0)
        }
        if b {
            *out.last_mut().unwrap() |= 128 >> (i % 8)
        }
    }
}
fn property(out: &mut Vec<u8>, tag: u8, bytes: &[u8]) {
    out.push(tag);
    number(out, bytes.len() as u64);
    out.extend(bytes);
}
fn streams(out: &mut Vec<u8>, blocks: &[Block], pos: u64) {
    if blocks.is_empty() {
        return;
    }
    out.push(6);
    number(out, pos);
    let packed = blocks.iter().flat_map(|b| b.packed.iter());
    number(out, packed.clone().count() as u64);
    out.push(9);
    for (_, s) in packed {
        number(out, s.size)
    }
    out.extend([0, 7, 11]);
    number(out, blocks.len() as u64);
    out.push(0);
    for b in blocks {
        number(out, b.coders.len() as u64);
        for c in &b.coders {
            out.push(
                c.id.len() as u8
                    | if c.inputs > 1 { 16 } else { 0 }
                    | if c.props.is_empty() { 0 } else { 32 },
            );
            out.extend(&c.id);
            if c.inputs > 1 {
                number(out, c.inputs as u64);
                out.push(1)
            }
            if !c.props.is_empty() {
                number(out, c.props.len() as u64);
                out.extend(&c.props)
            }
        }
        if b.coders.last().is_some_and(|c| c.id == BCJ2) {
            out.extend([3, 0, 4, 1, 5, 2, 0, 1, 2, 6])
        } else {
            for i in 1..b.coders.len() {
                number(out, i as u64);
                number(out, i as u64 - 1)
            }
        }
    }
    out.push(12);
    for c in blocks.iter().flat_map(|b| &b.coders) {
        number(out, c.size)
    }
    out.extend([0, 8]);
    if blocks.iter().any(|b| b.members.len() != 1) {
        out.push(13);
        for b in blocks {
            number(out, b.members.len() as u64)
        }
        out.push(9);
        for b in blocks {
            for &(size, _) in b.members.iter().take(b.members.len() - 1) {
                number(out, size)
            }
        }
    }
    out.extend([10, 1]);
    for (_, crc) in blocks.iter().flat_map(|b| &b.members) {
        out.extend(crc.unwrap().to_le_bytes())
    }
    out.extend([0, 0]);
}
pub(super) fn encoded(block: Block, offset: u64) -> Vec<u8> {
    let mut bytes = vec![23];
    streams(&mut bytes, &[block], offset);
    bytes
}
pub(super) fn catalog(files: &[ArchiveEntry], blocks: &[Block]) -> Vec<u8> {
    let mut out = vec![1, 4];
    streams(&mut out, blocks, 0);
    if blocks.is_empty() {
        out.push(0)
    }
    out.push(5);
    number(&mut out, files.len() as u64);
    if files.iter().any(|e| !e.has_stream) {
        let mut data = vec![];
        bitmap(&mut data, files.iter().map(|e| !e.has_stream));
        property(&mut out, 14, &data);
        data.clear();
        bitmap(
            &mut data,
            files
                .iter()
                .filter(|e| !e.has_stream)
                .map(|e| !e.is_directory),
        );
        property(&mut out, 15, &data)
    }
    let mut data = vec![0];
    for e in files {
        for w in e.name.encode_utf16().chain([0]) {
            data.extend(w.to_le_bytes())
        }
    }
    property(&mut out, 17, &data);
    for tag in [20, 21] {
        let valid = |e: &ArchiveEntry| {
            if tag == 20 {
                e.has_last_modified_date
            } else {
                e.has_windows_attributes
            }
        };
        if !files.iter().any(valid) {
            continue;
        }
        let all = files.iter().all(valid);
        data.clear();
        data.push(all as u8);
        if !all {
            bitmap(&mut data, files.iter().map(valid))
        }
        data.push(0);
        for e in files.iter().filter(|e| valid(e)) {
            if tag == 20 {
                data.extend(e.last_modified_date.0.to_le_bytes())
            } else {
                data.extend(e.windows_attributes.to_le_bytes())
            }
        }
        property(&mut out, tag, &data);
    }
    out.extend([0, 0]);
    out
}
