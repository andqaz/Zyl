//! Межсекционные ссылки для близких копий в LZMA2. Использует стандартную
//! модель LZMA и сохраняет словарь предыдущей секции после сброса вероятностей.
//! При слабом сходстве возвращает управление обычному кодеру SDK.
use super::{matches::common, model::Model, range::Encoder};
use std::io;

const CHUNK: usize = 2 << 20;
const MAX_MATCH: usize = 273;
const PROPS: u8 = 93;

/// Пробные байты служат только для отбора. Каждая ссылка проверяется полностью.
pub(super) fn candidate(data: &[u8], distance: usize) -> io::Result<Option<Vec<u8>>> {
    let tail = &data[distance..];
    if tail.len() < 256 << 10 {
        return Ok(None);
    }
    let mut misses = 0;
    let mut varied = 0;
    for i in (0..64).map(|n| n * (tail.len() / 64)) {
        if data[i..i + 32] != tail[i..i + 32] {
            misses += 1;
            if misses > 4 {
                return Ok(None);
            }
        }
        varied += usize::from(data[i..i + 32] != data[..32]);
    }
    if varied < 32 {
        return Ok(None);
    }
    let mut result = Vec::new();
    let mut pos = distance;
    while pos < data.len() {
        super::checkpoint()?;
        let end = (pos + CHUNK).min(data.len());
        let mut model = Model::new(PROPS, true).map_err(io::Error::other)?;
        let mut encoder = Encoder::new();
        let start = pos;
        while pos < end {
            let n = common(data, pos, pos - distance, (end - pos).min(MAX_MATCH));
            let (len, back) = if n >= 2 { (n, distance) } else { (0, 0) };
            model
                .symbol(&mut encoder, &data[..pos], len, back, data[pos])
                .map_err(io::Error::other)?;
            pos += len.max(1);
            if encoder.size() > 8192 {
                return Ok(None);
            }
        }
        let packed = encoder.finish();
        let size = end - start - 1;
        // 0xc0 сохраняет историю, но задаёт новые свойства и состояние.
        result.push(0xc0 | (size >> 16) as u8);
        result.extend((size as u16).to_be_bytes());
        result.extend(((packed.len() - 1) as u16).to_be_bytes());
        result.push(PROPS);
        result.extend(packed);
    }
    Ok(Some(result))
}
