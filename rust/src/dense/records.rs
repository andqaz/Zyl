//! Обнаружение серий строк одинаковой ширины. Запись в существующем
//! формате Dense Columns с разностями по вертикали.
pub(crate) fn candidate(src: &[u8], level: i32) -> std::io::Result<Option<Vec<u8>>> {
    if src.len() < 65536 {
        return Ok(None);
    }
    let mut coverage = 0;
    let mut body = Vec::new();
    let mut head = vec![2, 0, 0];
    let mut start = 0;
    let mut count = 0;
    let mut width = 0;
    let mut end = 0;
    for at in memchr::memchr_iter(b'\n', src).chain(std::iter::once(src.len())) {
        let n = at + 1 - end;
        if n != width || count == 65535 || at == src.len() {
            if (25..=4096).contains(&width) && count >= 8 {
                if body.is_empty() {
                    body.extend_from_slice(src);
                }
                coverage += width * count;
                head.extend_from_slice(&(start as u32).to_le_bytes());
                head.extend_from_slice(&(width as u16).to_le_bytes());
                head.extend_from_slice(&(count as u16).to_le_bytes());
                for j in 0..width {
                    let mut last = 0;
                    for i in 0..count {
                        let x = src[start + i * width + j];
                        body[start + j * count + i] = x.wrapping_sub(last);
                        last = x;
                    }
                }
            }
            width = n;
            start = end;
            count = 0;
        }
        count += 1;
        end = at + 1;
    }
    let groups = (head.len() - 3) / 8;
    if groups < 2 || coverage < src.len() / 5 {
        return Ok(None);
    }
    head[1..3].copy_from_slice(&(groups as u16).to_le_bytes());
    head.extend(zyl_codecs::zst::compress(&body, level.clamp(4, 8))?);
    if head.len() >= src.len() / 2 {
        return Ok(None);
    }
    Ok(Some(head))
}
#[cfg(test)]
mod tests {
    #[test]
    fn variable_sections_roundtrip() {
        let mut input = b"short header\n".to_vec();
        for width in [31, 100, 33, 256, 99] {
            for i in 0..512 {
                input.extend(format!("{i:0width$}\n").as_bytes());
            }
        }
        input.extend_from_slice(b"unfinished");
        let packed = super::candidate(&input, 9).unwrap().unwrap();
        assert_eq!(super::super::restore(&packed, input.len()).unwrap(), input);
    }
}
