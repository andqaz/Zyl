//! Независимые проверки кодеков Zyl. Сверяют двоичные потоки через
//! flate2, проверяют лимиты, обрыв и отсутствие паники на неверных данных.
use anyhow::Result;
use std::io::{Read, Write};
use zyl_rs::codecs::{decode, encode};

fn random(n: usize, seed: u32) -> Vec<u8> {
    let mut state = seed;
    (0..n)
        .map(|_| {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            state as u8
        })
        .collect()
}
#[test]
fn boundaries() -> Result<()> {
    for n in [
        0, 1, 2, 3, 258, 273, 1023, 1024, 32768, 65535, 65536, 65537, 131073,
    ] {
        let mut raw = random(n, 1029);
        raw.extend_from_within(..);
        for name in ["deflate", "gz", "lzma", "lzma2", "xz"] {
            let bytes = encode(name, &raw, 5)?;
            assert_eq!(decode(name, &bytes, raw.len())?, raw);
            if n > 0 {
                assert!(decode(name, &bytes, raw.len() - 1).is_err())
            }
            assert!(decode(name, &bytes[..bytes.len() - 1], raw.len()).is_err());
        }
    }
    Ok(())
}
#[test]
fn deflate_matrix() -> Result<()> {
    for level in 1..=9 {
        let mut raw = random(4500, level);
        raw.extend_from_within(50..4000);
        raw.extend(vec![7; 65536]);
        let bytes = encode("deflate", &raw, level)?;
        let mut reference = Vec::new();
        flate2::read::DeflateDecoder::new(&bytes[..]).read_to_end(&mut reference)?;
        assert_eq!(reference, raw);
        let mut encoder =
            flate2::write::DeflateEncoder::new(Vec::new(), flate2::Compression::new(level));
        encoder.write_all(&raw)?;
        assert_eq!(decode("deflate", &encoder.finish()?, raw.len())?, raw);
    }
    Ok(())
}
#[test]
fn mutated_inputs() -> Result<()> {
    // У сырых потоков нет CRC. Допустим иной результат в пределах лимита,
    // но повреждённый контейнер с ошибочной CRC публиковать нельзя.
    for name in ["deflate", "gz", "lzma", "lzma2", "xz"] {
        let raw = b"example data / ".repeat(128);
        let mut data = encode(name, &raw, 6)?;
        for i in 0..data.len() {
            for bit in [1, 16, 128] {
                data[i] ^= bit;
                if let Ok(out) = decode(name, &data, 4096) {
                    assert!(out.len() <= 4096);
                    if matches!(name, "gz" | "xz") {
                        assert_eq!(out, raw)
                    }
                }
                data[i] ^= bit;
            }
        }
    }
    Ok(())
}
