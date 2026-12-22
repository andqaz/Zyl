//! Выбор режима для блоков с кодом и текстом. Анализирует
//! выборку, чтобы писатель выбрал глубину поиска и фильтр машинных инструкций.

pub(super) enum Strategy {
    Machine,
    Text,
}

/// Отбирает блоки по содержимому без привязки к расширению или пути.
pub(super) fn classify(data: &[u8]) -> Option<Strategy> {
    if data.len() < 32 * 1024 {
        return None;
    }
    let mut calls = 0;
    let mut printable = 0;
    let mut words = 0;
    const SAMPLES: usize = 16;
    const SPAN: usize = 512;
    for i in 0..SAMPLES {
        let start = i * (data.len() / SAMPLES);
        let fragment = &data[start..start + SPAN];
        for &b in fragment {
            printable += usize::from(matches!(b, b' '..=b'~' | b'\n' | b'\r' | b'\t'));
            words += usize::from(b.is_ascii_alphabetic());
        }
        calls += memchr::memchr2_iter(0xe8, 0xe9, fragment)
            .filter(|&j| matches!(fragment.get(j + 4), Some(0 | 255)))
            .count();
    }
    if calls >= 6 {
        Some(Strategy::Machine)
    } else if printable >= SPAN * SAMPLES * 9 / 10 && words > SPAN * SAMPLES / 4 {
        Some(Strategy::Text)
    } else {
        None
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn classify_and_decode() {
        for (pattern, machine) in [
            (b"source text\n".as_slice(), false),
            (&[0xe8, 1, 2, 0, 0], true),
        ] {
            let src = pattern.repeat(8000);
            let strategy = classify(&src).unwrap();
            assert_eq!(matches!(strategy, Strategy::Machine), machine);
            let (tag, bytes) = if machine {
                crate::dense::machine(src.clone(), 5, (0, src.clone())).unwrap()
            } else {
                crate::blocks::encode(src.clone(), 8).unwrap()
            };
            assert_eq!(
                crate::blocks::decode(tag, &bytes, src.len(), &[]).unwrap(),
                src
            );
        }
        assert!(classify(&[0; 65536]).is_none());
    }
}
