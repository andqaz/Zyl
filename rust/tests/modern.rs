//! Регрессионные тесты новых кодеков. Проверяют границы блоков, составные
//! кадры и отказ при порче структуры независимо от наличия консольного 7-Zip.
use std::io::{Read, Write};
use zyl_codecs::{bz, zst};

#[test]
fn bzip_block_boundaries_and_crc() -> std::io::Result<()> {
    let mut data = Vec::new();
    for i in 0..45000u32 {
        data.extend_from_slice(&i.to_le_bytes())
    }
    data.extend([9; 4096]);
    let mut enc = bz::Encoder::new(Vec::new(), 1);
    for chunk in data.chunks(97) {
        enc.write_all(chunk)?
    }
    let encoded = enc.finish()?;
    let mut both = encoded.clone();
    both.extend_from_slice(&encoded);
    let mut dst = Vec::new();
    bz::Decoder::new(&both[..], true).read_to_end(&mut dst)?;
    assert_eq!(dst, [&data[..], &data[..]].concat());
    for offset in [0, 4, 10, encoded.len() - 2] {
        let mut corrupt = encoded.clone();
        corrupt[offset] ^= 1;
        assert!(
            bz::Decoder::new(&corrupt[..], true)
                .read_to_end(&mut Vec::new())
                .is_err()
        )
    }
    Ok(())
}

#[test]
fn zstandard_stream_and_history() -> std::io::Result<()> {
    let mut raw = Vec::new();
    for i in 0..70000 {
        raw.extend(format!("Отчёт / {i:06} / 日誌 / {}\n", i % 41).as_bytes())
    }
    let compressed = zst::compress(&raw, 5)?;
    assert!(compressed.len() < raw.len() / 2);
    let mut decoded = Vec::new();
    zst::Decoder::new(&compressed[..]).read_to_end(&mut decoded)?;
    assert_eq!(decoded, raw);
    let mut broken = compressed;
    *broken.last_mut().unwrap() ^= 1;
    assert!(
        zst::Decoder::new(&broken[..])
            .read_to_end(&mut Vec::new())
            .is_err()
    );
    Ok(())
}

#[test]
fn zstandard_size_and_truncation() -> std::io::Result<()> {
    let data = b"compress me".repeat(333);
    let encoded = zst::compress(&data, 5)?;
    for n in 0..encoded.len() {
        assert!(zst::decompress(&encoded[..n], data.len()).is_err())
    }
    assert!(zst::decompress(&encoded, data.len() - 1).is_err());
    assert!(zst::decompress(&encoded, data.len() + 1).is_err());
    assert_eq!(zst::decompress(&encoded, data.len())?, data);
    Ok(())
}

#[test]
fn zstd_literal_only_block() -> std::io::Result<()> {
    let mut state = 123456789u32;
    let raw: Vec<_> = (0..131072)
        .map(|_| {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            (state >> 25) as u8
        })
        .collect();
    let frame = zst::compress(&raw, 5)?;
    assert!(frame.len() < raw.len() * 9 / 10);
    assert_eq!(zst::decompress(&frame, raw.len())?, raw);
    Ok(())
}
