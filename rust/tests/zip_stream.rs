//! Проверяет потоковый ZIP на границе словаря DEFLATE, при неполном чтении
//! и при отказе получателя. Для декодирования используется независимый читатель.
#![cfg(feature = "native-deflate")]

use std::io::{self, Cursor, Read};
use zyl_codecs::{Compression, crc32, write::parallel_zip};

#[test]
fn history_and_short_tail_roundtrip() -> io::Result<()> {
    // Начало второго блока повторяет последние 16 КиБ первого.
    let mut seed = 17u32;
    let mut data: Vec<u8> = (0..1 << 20)
        .map(|_| {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            seed as u8
        })
        .collect();
    data.extend_from_within(data.len() - (16 << 10)..);
    data.resize((2 << 20) + 1, 7);
    for (level, len) in [(1, 1 << 20), (5, 2 << 20), (9, data.len())] {
        let mut out = Vec::new();
        let mut hash = crc32::Hasher::new();
        parallel_zip(
            &mut &data[..len],
            &mut out,
            len as u64,
            Compression::new(level),
            &mut hash,
        )?;
        let mut decoded = Vec::new();
        flate2::read::DeflateDecoder::new(&out[..]).read_to_end(&mut decoded)?;
        assert!(decoded == data[..len]);
        assert_eq!(hash.finalize(), crc32::hash(&decoded));
    }
    Ok(())
}

#[test]
fn truncated_entry_cannot_be_published() {
    let mut zip = zip::ZipWriter::new(Cursor::new(Vec::new()));
    let mut short = io::repeat(0).take(1 << 20);
    let result = zip.add_reader(
        "short.bin",
        zip::write::SimpleFileOptions::default(),
        &mut short,
        25 << 20,
    );
    assert_eq!(result.unwrap_err().kind(), io::ErrorKind::UnexpectedEof);
    assert!(zip.finish().is_err());
}

#[test]
fn write_failure_reaches_caller() {
    let mut limited = [0u8; 1];
    let result = parallel_zip(
        &mut io::repeat(9),
        &mut limited.as_mut_slice(),
        3 << 20,
        Compression::default(),
        &mut crc32::Hasher::new(),
    );
    assert_eq!(result.unwrap_err().kind(), io::ErrorKind::WriteZero);
}

/// Случайные данные не должны занимать больше серии блоков Stored.
/// Проверяем и конец потока, и продолжение сжатия после такого блока.
#[test]
fn incompressible_block_has_bounded_overhead() -> io::Result<()> {
    if rayon::current_num_threads() < 2 {
        return Ok(());
    }
    let mut state = 49u32;
    let block: Vec<u8> = (0..1 << 20)
        .map(|_| {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            state as u8
        })
        .collect();
    for data in [block.clone(), [block.as_slice(), &[5; 1024]].concat()] {
        let mut out = Vec::new();
        parallel_zip(
            &mut &data[..],
            &mut out,
            data.len() as u64,
            Compression::new(1),
            &mut crc32::Hasher::new(),
        )?;
        assert!(out.len() <= data.len() + 5 * 18);
        let mut decoded = Vec::new();
        flate2::read::DeflateDecoder::new(&out[..]).read_to_end(&mut decoded)?;
        assert!(decoded == data);
    }
    Ok(())
}
