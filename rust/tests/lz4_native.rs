//! Проверяет независимые и сцепленные кадры LZ4, перекрытия словаря
//! и отказы на обрывах потока без привлечения эталонной библиотеки.
use std::io::{Read, Write};
use zyl_codecs::lz4::{FrameDecoder, FrameEncoder, block};

fn frame(data: &[u8]) -> std::io::Result<Vec<u8>> {
    let mut writer = FrameEncoder::new(Vec::new());
    for piece in data.chunks(101) {
        writer.write_all(piece)?;
    }
    writer.finish()
}

#[test]
fn concatenated_frames_and_skippable_section() -> std::io::Result<()> {
    let data = b"abcdef0123456789".repeat(32771);
    let mut encoded = frame(&[])?;
    encoded.extend(0x184d2a50u32.to_le_bytes());
    encoded.extend(3u32.to_le_bytes());
    encoded.extend(b"abc");
    encoded.extend(frame(&data)?);
    encoded.extend(frame(b"tail")?);
    let mut decoded = Vec::new();
    FrameDecoder::new(encoded.as_slice()).read_to_end(&mut decoded)?;
    assert_eq!(&decoded[..data.len()], data);
    assert_eq!(&decoded[data.len()..], b"tail");
    Ok(())
}

#[test]
fn truncation_and_checksum() -> std::io::Result<()> {
    let encoded = frame(&[7; 1000])?;
    for n in 0..encoded.len() {
        let mut decoder = FrameDecoder::new(&encoded[..n]);
        assert!(
            decoder.read_to_end(&mut Vec::new()).is_err(),
            "accepted {n} bytes"
        );
    }
    for n in [0, 4, 6, encoded.len() - 1] {
        let mut changed = encoded.clone();
        changed[n] ^= 1;
        assert!(
            FrameDecoder::new(changed.as_slice())
                .read_to_end(&mut Vec::new())
                .is_err()
        );
    }
    Ok(())
}

#[test]
fn overlapping_match_and_invalid_distance() -> std::io::Result<()> {
    let valid = [0x24, b'a', b'b', 2, 0, 0x50, 1, 2, 3, 4, 5];
    assert_eq!(
        block::decompress(&valid, 15)?,
        b"ababababab\x01\x02\x03\x04\x05"
    );
    for n in [0, 3, 255] {
        let mut bad = valid;
        bad[3] = n;
        assert!(block::decompress(&bad, 15).is_err());
    }
    assert!(block::decompress(&valid, 14).is_err());
    assert!(block::decompress(&[0xf0, 255], 16).is_err());
    Ok(())
}
