//! Словарь RFC 7932 из приложения A и преобразования из приложения B.
//! Данные стандарта встроены в ядро, загрузка словаря с диска не требуется.
use super::invalid;
use std::{io::Result, sync::OnceLock};
const WORDS: &[u8; 122784] = include_bytes!("dictionary.bin");
const TRANSFORMS: &[u8; 648] = include_bytes!("transforms.bin");
const DEPTH: [usize; 25] = [
    0, 0, 0, 0, 10, 10, 11, 11, 10, 10, 10, 10, 10, 9, 9, 8, 7, 7, 8, 7, 7, 6, 6, 5, 5,
];
const BASE: [usize; 25] = {
    let mut start = [0; 25];
    let mut i = 5;
    while i <= 24 {
        start[i] = start[i - 1] + ((i - 1) << DEPTH[i - 1]);
        i += 1;
    }
    start
};
struct Form {
    prefix: &'static [u8],
    kind: u8,
    suffix: &'static [u8],
}
fn forms() -> &'static [Form] {
    static LIST: OnceLock<Vec<Form>> = OnceLock::new();
    LIST.get_or_init(|| {
        let mut rest = TRANSFORMS.as_slice();
        let mut list = Vec::new();
        while let Some((prefix, tail)) = field(rest) {
            let Some((&kind, after)) = tail.split_first() else {
                break;
            };
            let Some((suffix, next)) = field(after) else {
                break;
            };
            list.push(Form {
                prefix,
                kind,
                suffix,
            });
            rest = next;
        }
        list
    })
}
fn field(data: &[u8]) -> Option<(&[u8], &[u8])> {
    let n = data.iter().position(|&v| v == 0)?;
    Some((&data[..n], &data[n + 1..]))
}
pub(super) fn append(out: &mut Vec<u8>, len: usize, id: usize, end: usize) -> Result<()> {
    if !(4..=24).contains(&len) {
        return Err(invalid());
    }
    let bits = DEPTH[len];
    let form = forms().get(id >> bits).ok_or_else(invalid)?;
    let at = BASE[len] + len * (id & ((1 << bits) - 1));
    let mut word = &WORDS[at..at + len];
    match form.kind {
        3..=11 => word = &word[len.min(form.kind as usize - 2)..],
        12..=20 => word = &word[..len.saturating_sub(form.kind as usize - 11)],
        _ => (),
    }
    if out.len() + form.prefix.len() + form.suffix.len() + word.len() > end {
        return Err(invalid());
    }
    out.extend_from_slice(form.prefix);
    let mut i = out.len();
    out.extend_from_slice(word);
    if matches!(form.kind, 1 | 2) {
        while i < out.len() {
            let (offset, mask) = match out[i] {
                0..=191 => (0, if out[i].is_ascii_lowercase() { 32 } else { 0 }),
                192..=223 => (1, 32),
                _ => (2, 5),
            };
            if let Some(v) = out.get_mut(i + offset) {
                *v ^= mask
            }
            if form.kind == 1 {
                break;
            }
            i += offset + 1;
        }
    }
    out.extend_from_slice(form.suffix);
    Ok(())
}
