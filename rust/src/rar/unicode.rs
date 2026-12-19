//! Восстанавливает UTF-16 из парного ANSI/Unicode имени RAR 3.x–4.x.
//! Индексы копирования относятся к позициям исходной однобайтовой строки.
use anyhow::{Context, Result, ensure};

pub(super) fn decode(raw: &[u8]) -> Result<String> {
    let Some(end) = raw.iter().position(|&c| c == 0) else {
        return Ok(std::str::from_utf8(raw)?.to_owned());
    };
    let base = &raw[..end];
    let mut bytes = raw[end + 1..].iter().copied();
    let high = bytes.next().context("missing RAR Unicode prefix")?;
    let mut words = Vec::new();
    while let Some(flags) = bytes.next() {
        for shift in [6, 4, 2, 0] {
            let Some(low) = bytes.next() else { break };
            match (flags >> shift) & 3 {
                0 => words.push(low as u16),
                1 => words.push(u16::from_le_bytes([low, high])),
                2 => words.push(u16::from_le_bytes([
                    low,
                    bytes.next().context("short RAR UTF-16")?,
                ])),
                _ => {
                    let n = (low & 127) as usize + 2;
                    let (delta, upper) = if low & 128 == 0 {
                        (0, 0)
                    } else {
                        (bytes.next().context("missing RAR name delta")?, high)
                    };
                    let slice = base
                        .get(words.len()..words.len() + n)
                        .context("invalid RAR name span")?;
                    words.extend(
                        slice
                            .iter()
                            .map(|b| u16::from_le_bytes([b.wrapping_add(delta), upper])),
                    );
                }
            }
            ensure!(words.len() <= 65535, "RAR name too long");
        }
    }
    ensure!(!words.is_empty() && !words.contains(&0), "invalid RAR name");
    Ok(String::from_utf16(&words)?)
}

#[cfg(test)]
mod tests {
    use super::decode;
    #[test]
    fn unicode_runs() {
        assert_eq!(
            decode(b"abcd\0\x04\xf0\0\x80\xaf").unwrap(),
            "ab\u{412}\u{413}"
        );
        assert_eq!(decode(b"x\0\0\xa0\x3d\xd8\x80\xde").unwrap(), "🚀");
        assert!(decode(b"x\0\0\xc0\x02").is_err());
        assert!(decode(b"x\0\0\x80\x01").is_err());
    }
}
