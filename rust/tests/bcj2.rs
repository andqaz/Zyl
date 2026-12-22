//! Проверки границ потоков BCJ2. Восстанавливают адреса после разбиения
//! инструкции любым чтением и проверяют отказ при обрыве каждого входа.
use std::io::{self, Read};
use zyl_codecs::{Bcj2Reader, split_branches};

struct Short<'a>(&'a [u8], usize);
impl Read for Short<'_> {
    fn read(&mut self, bytes: &mut [u8]) -> io::Result<usize> {
        let count = bytes.len().min(self.1);
        self.0.read(&mut bytes[..count])
    }
}

fn separate(data: &[u8], chunk: usize) -> io::Result<Vec<Vec<u8>>> {
    let mut main = Vec::new();
    let result = split_branches(Short(data, chunk), &mut main, data.len() as u64)?;
    assert_eq!(result.main, main.len() as u64);
    let mut channels = vec![main];
    for mut part in result.side {
        let mut bytes = Vec::new();
        part.read_to_end(&mut bytes)?;
        channels.push(bytes)
    }
    Ok(channels)
}

fn join(parts: &[Vec<u8>], size: usize, chunk: usize) -> io::Result<Vec<u8>> {
    let mut input = Bcj2Reader::new(parts.iter().map(Vec::as_slice).collect(), size as u64)?;
    let mut bytes = vec![0; size];
    for dst in bytes.chunks_mut(chunk) {
        input.read_exact(dst)?
    }
    assert_eq!(input.read(&mut [0; 1])?, 0);
    Ok(bytes)
}

#[test]
fn fragmented_branches() -> io::Result<()> {
    let src = [
        0xe8, 0, 0, 0, 0, 0xe9, 0xf6, 0xff, 0xff, 0xff, 0x0f, 0x85, 0, 0, 0, 0, 0xe8, 0xff,
    ]
    .repeat(257);
    let expected = separate(&src, src.len())?;
    for n in 1..=17 {
        let channels = separate(&src, n)?;
        assert_eq!(channels, expected);
        assert_eq!(join(&channels, src.len(), 18 - n)?, src);
    }
    for channel in 0..4 {
        let mut bad = expected.clone();
        assert!(!bad[channel].is_empty());
        bad[channel].truncate(expected[channel].len() / 2);
        assert!(join(&bad, src.len(), 33).is_err());
    }
    Ok(())
}

#[test]
fn spill_and_size_changes() -> io::Result<()> {
    let src = [0xe8, 0, 0, 0, 0, 0xe9, 0, 0, 0, 0].repeat(270000);
    let channels = separate(&src, 65535)?;
    assert!(channels[1].len() > 1 << 20 && channels[2].len() > 1 << 20);
    assert_eq!(join(&channels, src.len(), 4097)?, src);
    for wrong in [1, 3] {
        assert!(split_branches(&[1u8, 2][..], io::sink(), wrong).is_err());
    }
    Ok(())
}
