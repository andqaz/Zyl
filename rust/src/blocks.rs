//! Блочные кодеки ZYL. Размер распаковки ограничен до обращения к декодеру.
use anyhow::{Result, bail, ensure};
use byteorder::{LittleEndian as Le, ReadBytesExt};
pub(crate) const GROUP: usize = 64;
pub(crate) const WIDE: u8 = 13;
pub(crate) const BLOCK: usize = 1 << 20;
pub(crate) fn encode(data: Vec<u8>, level: i32) -> Result<(u8, Vec<u8>)> {
    if data.is_empty() || level == 0 {
        return Ok((0, data));
    }
    let compressed = compress(&data, level)?;
    Ok(if compressed.len() < data.len() {
        (1, compressed)
    } else {
        (0, data)
    })
}
pub(crate) fn compress(data: &[u8], level: i32) -> Result<Vec<u8>> {
    let mut strength = [0, 3, 4, 5, 6, 6, 9, 12, 15, 19][level as usize];
    // При малом числе ядер длинный поиск в несжимаемых участках мешает
    // параллельному чтению. Проверяем, что на блоке чередуются оба режима.
    if level == 5 && rayon::current_num_threads() <= 2 && data.len() >= 256 * 1024 {
        let mut low = 0;
        let mut high = 0;
        for sample in data.as_chunks::<8192>().0.iter().map(|c| &c[..128]) {
            let mask = sample.iter().fold(0u64, |mask, b| mask | (1 << (b & 63)));
            match mask.count_ones() {
                0..=20 => low += 1,
                48.. => high += 1,
                _ => {}
            }
        }
        let samples = data.len() / 8192;
        if low * 3 >= samples && high * 6 >= samples {
            strength = 3;
        }
    }
    Ok(zyl_codecs::zst::compress(data, strength)?)
}
pub(crate) fn inflate(src: &[u8], size: usize) -> Result<Vec<u8>> {
    Ok(zyl_codecs::zst::decompress(src, size)?)
}
pub(crate) fn decode(codec: u8, src: &[u8], size: usize, base: &[u8]) -> Result<Vec<u8>> {
    ensure!(size <= BLOCK);
    match codec {
        0 if src.len() == size => Ok(src.to_vec()),
        1 => inflate(src, size),
        2 => {
            let raw = zyl_codecs::lz4::block::decompress(src, size)?;
            ensure!(raw.len() == size);
            Ok(raw)
        }
        3 => split(src, size),
        4 if !base.is_empty() => references(src, size, base, 512),
        6 if !base.is_empty() => references(src, size, base, 64),
        5 => crate::dense::restore(src, size),
        _ => bail!("invalid codec {codec}"),
    }
}
fn split(src: &[u8], size: usize) -> Result<Vec<u8>> {
    const TILE: usize = 128;
    let width = (size / TILE).div_ceil(8);
    ensure!(width < src.len());
    let bits = &src[..width];
    let raw = bits
        .iter()
        .map(|b| b.count_ones() as usize * TILE)
        .sum::<usize>();
    ensure!(raw > 0 && raw + width < src.len() && raw < size);
    let pivot = src.len() - raw;
    let text = inflate(&src[width..pivot], size - raw)?;
    let mut a = text.as_slice();
    let mut b = &src[pivot..];
    let mut out = Vec::with_capacity(size);
    for i in 0..size / TILE {
        let buf = if bits[i / 8] & (1 << (i % 8)) == 0 {
            &mut a
        } else {
            &mut b
        };
        ensure!(buf.len() >= TILE);
        out.extend(&buf[..TILE]);
        *buf = &buf[TILE..]
    }
    ensure!(b.is_empty());
    out.extend(a);
    Ok(out)
}
fn references(src: &[u8], size: usize, base: &[u8], minimum: usize) -> Result<Vec<u8>> {
    ensure!(src.len() >= 15);
    let mut tail = &src[src.len() - 3..];
    let codec = tail.read_u8()?;
    let count = tail.read_u16::<Le>()? as usize;
    ensure!(codec <= 3 && count > 0 && count * 12 + 3 <= src.len());
    let end = src.len() - count * 12 - 3;
    let mut rows = &src[end..];
    let mut spans = Vec::with_capacity(count);
    let (mut at, mut plain) = (0, size);
    for _ in 0..count {
        let dst = rows.read_u32::<Le>()? as usize;
        let start = rows.read_u32::<Le>()? as usize;
        let len = rows.read_u32::<Le>()? as usize;
        ensure!(
            len >= minimum
                && dst >= at
                && dst <= size
                && len <= size - dst
                && start <= base.len()
                && len <= base.len() - start
        );
        spans.push((dst, &base[start..start + len]));
        at = dst + len;
        plain -= len;
    }
    let raw = decode(codec, &src[..end], plain, &[])?;
    let mut literals = raw.as_slice();
    let mut out = Vec::with_capacity(size);
    for (dst, data) in spans {
        let gap = dst - out.len();
        out.extend(&literals[..gap]);
        literals = &literals[gap..];
        out.extend(data)
    }
    out.extend(literals);
    Ok(out)
}
