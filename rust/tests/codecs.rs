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
fn zip_executable_boundaries_read_with_flate2() -> Result<()> {
    use zyl_codecs::{Compression, write::DeflateEncoder};
    for size in [
        32768,
        32769,
        256 << 10,
        (256 << 10) + 1,
        1 << 20,
        (1 << 20) + 1,
    ] {
        let mut src = random(size, 17);
        src[..2].copy_from_slice(b"MZ");
        src.copy_within(0..16384, 16384);
        let packed = DeflateEncoder::encode_zip_slice(&src, Compression::new(5))?;
        let mut restored = Vec::new();
        flate2::read::DeflateDecoder::new(&packed[..]).read_to_end(&mut restored)?;
        assert!(restored == src);
    }
    Ok(())
}

#[test]
fn full_source_frame_does_not_change_short_frame_settings() -> Result<()> {
    use zyl_rs::codecs::zst;
    let mut source = Vec::new();
    for i in 0..30000 {
        writeln!(source, "fn record_{i}() -> usize {{ {i} + 1000 }}")?;
    }
    let short = &source[..128 << 10];
    let full = &source[..1 << 20];
    let initial = zst::compress(short, 6)?;
    #[cfg(feature = "alternate-codecs")]
    if let Some(tail) = zst::compress_text_tail(short) {
        let mut decoded = Vec::new();
        zst::Decoder::new(tail?.as_slice()).read_to_end(&mut decoded)?;
        assert!(decoded == short);
        assert!(zst::compress_text_tail(full).is_none());
        assert!(initial == zst::compress(short, 6)?);
    }
    let frame = zst::compress(full, 6)?;
    assert!(initial == zst::compress(short, 6)?);
    assert!(frame == zst::compress(full, 6)?);
    let mut restored = Vec::new();
    zst::Decoder::new(frame.as_slice()).read_to_end(&mut restored)?;
    assert!(restored == full);
    Ok(())
}

#[test]
fn text_and_binary_frames_are_independent() -> Result<()> {
    use zyl_rs::codecs::zst;
    let text = "Пример документа · Example text · 文本\n".repeat(4096);
    let binary = random(131072, 11);
    let first = zst::compress(&binary, 6)?;
    let doc = zst::compress(text.as_bytes(), 6)?;
    let code = zst::compress_x86(&binary, 9)?;
    assert!(first == zst::compress(&binary, 6)?);
    for (frame, input) in [
        (code, binary.as_slice()),
        (doc, text.as_bytes()),
        (first, &binary[..]),
    ] {
        let mut legacy = Vec::new();
        zst::Decoder::new(frame.as_slice()).read_to_end(&mut legacy)?;
        assert!(legacy == input);
    }
    Ok(())
}

#[test]
fn numeric_frames_do_not_change_next_encoder() -> Result<()> {
    use zyl_rs::codecs::zst;
    let source = b"fn example() { println!(\"hello\"); }\n".repeat(4096);
    let initial = zst::compress(&source, 5)?;
    let rows = b"2026-01-01,123456789,123.45,report\n".repeat(4096);
    let packed = zst::compress(&rows, 5)?;
    assert!(zst::decompress(&packed, rows.len())? == rows);
    assert!(zst::compress(&source, 5)? == initial);
    Ok(())
}

#[test]
fn independent_zyl_frames() -> Result<()> {
    use zyl_rs::codecs::zst;

    // Меняем уровни и длины на одном потоке, затем читаем кадры в обратном
    // порядке. Ни один кадр не должен ссылаться на предыдущий словарь.
    let mut frames = Vec::new();
    for (len, level) in [(4095, 3), (4096, 6), (65537, 6), (1 << 20, 9), (8192, 3)] {
        let mut data = random(len, len as u32);
        data.copy_within(..len / 2, len / 2);
        frames.push((zst::compress(&data, level)?, data));
    }
    for (mut packed, expected) in frames.into_iter().rev() {
        let n = expected.len();
        let mut legacy = Vec::new();
        zst::Decoder::new(packed.as_slice()).read_to_end(&mut legacy)?;
        assert_eq!(legacy, expected);
        assert_eq!(zst::decompress(&packed, n)?, expected);
        assert!(zst::decompress(&packed, n - 1).is_err());
        assert!(zst::decompress(&packed[..packed.len() - 1], n).is_err());
        packed.push(0);
        assert!(zst::decompress(&packed, n).is_err());
        packed.pop();
        *packed.last_mut().unwrap() ^= 1;
        assert!(zst::decompress(&packed, n).is_err());
    }
    Ok(())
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
fn deflate_binary_boundaries() -> Result<()> {
    // Короткие ссылки на границе допустимой дистанции перемежаются
    // несжимаемыми ресурсами и длинными цепочками одинаковых префиксов.
    for size in [32767, 32768, 32769, 65536, 131072, 131073, 1048579] {
        let mut data = random(size, 521);
        for (i, record) in data[..size / 2]
            .as_chunks_mut::<17>()
            .0
            .iter_mut()
            .enumerate()
        {
            record[..8].copy_from_slice(b"abcdefgh");
            record[8..12].copy_from_slice(&(i as u32 % 37).to_le_bytes());
        }
        for distance in [4096, 8192, 16384, 16385] {
            data.copy_within(0..3, distance);
        }
        let bytes = encode("deflate", &data, 5)?;
        let mut plain = Vec::new();
        flate2::read::DeflateDecoder::new(&bytes[..]).read_to_end(&mut plain)?;
        assert!(plain == data);
        assert!(decode("deflate", &bytes, size)? == data);
    }
    Ok(())
}

#[test]
fn zip_backend_interoperability() -> Result<()> {
    use zyl_codecs::{Compression, bufread::DeflateDecoder, write::DeflateEncoder};
    let mut restored = Vec::new();
    for size in [63, 64, 32767, 32768, 131073, 8 << 20] {
        let mut raw = random(size / 2, 31);
        raw.resize(size, 0x53);
        for level in [5, 7, 9] {
            let mut packed = DeflateEncoder::encode_zip_slice(&raw, Compression::new(level))?;
            let mut reference = Vec::new();
            flate2::read::DeflateDecoder::new(&packed[..]).read_to_end(&mut reference)?;
            assert!(reference == raw);
            DeflateDecoder::decode_buffered(&packed, size, &mut restored)?;
            assert!(restored == raw);
            let last = packed.pop().unwrap();
            assert!(DeflateDecoder::decode_buffered(&packed, size, &mut restored).is_err());
            packed.extend([last, 0]);
            assert!(DeflateDecoder::decode_buffered(&packed, size, &mut restored).is_err());
        }
    }
    Ok(())
}

#[test]
fn buffered_zip_limits_and_reuse() -> Result<()> {
    use zyl_codecs::bufread::DeflateDecoder;
    let mut buffer = Vec::new();
    for size in [(8 << 20) + 1, 8 << 20, 131073, 32768] {
        let raw = vec![0x91; size];
        let mut packed = encode("deflate", &raw, 5)?;
        DeflateDecoder::decode_buffered(&packed, size, &mut buffer)?;
        assert!(buffer == raw);
        assert!(DeflateDecoder::decode_buffered(&packed, size - 1, &mut buffer).is_err());
        packed.push(0);
        assert!(DeflateDecoder::decode_buffered(&packed, size, &mut buffer).is_err());
    }
    let oversized = DeflateDecoder::MAX_BUFFERED + 1;
    assert!(DeflateDecoder::decode_buffered(&[], oversized, &mut buffer).is_err());
    Ok(())
}

#[test]
fn deflate_periodic_tail() -> Result<()> {
    for n in [65535, 65536, 131072, (1 << 20) + 579] {
        let mut raw = b"repeating payload"
            .iter()
            .copied()
            .cycle()
            .take(n)
            .collect::<Vec<_>>();
        for last in [raw[n - 1], 0xff] {
            raw[n - 1] = last;
            let bytes = encode("deflate", &raw, 5)?;
            let mut reference = Vec::new();
            flate2::read::DeflateDecoder::new(&bytes[..]).read_to_end(&mut reference)?;
            assert_eq!(reference, raw);
            assert_eq!(decode("deflate", &bytes, n)?, raw);
        }
    }
    Ok(())
}

#[test]
fn parallel_matches_streaming_with_stored_and_dynamic_blocks() -> Result<()> {
    use zyl_codecs::{Compression, write::DeflateEncoder};
    let chunk = 1 << 20;
    let mut raw = vec![0x35; chunk];
    raw.extend(random(chunk, 84));
    raw.extend_from_within(..chunk);
    raw.extend(random(50000, 55));
    raw.resize(4 * chunk + 319, 8);
    for level in [1, 5, 9] {
        let mut stream = DeflateEncoder::new(Vec::new(), Compression::new(level));
        stream.write_all(&raw)?;
        let expected = stream.finish()?;
        let parallel = DeflateEncoder::encode_slice(&raw, Compression::new(level))?;
        assert!(parallel == expected, "changed stream at level {level}");
        let mut reference = Vec::new();
        flate2::read::DeflateDecoder::new(&parallel[..]).read_to_end(&mut reference)?;
        assert!(reference == raw);
        assert!(decode("deflate", &parallel, raw.len())? == raw);
    }
    Ok(())
}

#[test]
fn reused_buffer_never_supplies_the_next_zip_dictionary() -> Result<()> {
    use zyl_codecs::bufread::DeflateDecoder;
    let mut buffer = vec![0x53; 32768];
    for raw in [vec![0xa7; 130_000], Vec::new(), random(12000, 72)] {
        let encoded = encode("deflate", &raw, 5)?;
        let mut decoder = DeflateDecoder::with_buffer(&encoded[..], buffer);
        let mut decoded = Vec::new();
        decoder.read_to_end(&mut decoded)?;
        assert_eq!(decoded, raw);
        let (remaining, recycled) = decoder.into_parts();
        assert!(remaining.is_empty());
        buffer = recycled;
    }
    // Фиксированное дерево, длина 3 со смещением 1 до первого литерала.
    let invalid = [3u8, 2, 0];
    let mut decoder = DeflateDecoder::with_buffer(&invalid[..], buffer);
    assert!(decoder.read_to_end(&mut Vec::new()).is_err());
    Ok(())
}

#[test]
fn bounded_encoding_matches_in_memory_zip() -> Result<()> {
    use zyl_codecs::{Compression, write::DeflateEncoder};
    let mut data = random(1 << 20, 22);
    data.extend(vec![42; 1 << 20]);
    data.extend(random(1 << 20, 23));
    data.extend_from_within(..(1 << 20) + 13);
    let level = Compression::new(5);
    let expected = DeflateEncoder::encode_slice(&data, level)?;
    for workers in [1, 2, 3, 4] {
        let pool = rayon::ThreadPoolBuilder::new()
            .num_threads(workers)
            .build()?;
        let (actual, crc) =
            pool.install(|| DeflateEncoder::encode_bounded(&data[..], data.len(), level))?;
        assert!(actual == expected);
        assert_eq!(crc, zyl_codecs::crc32::hash(&data));
    }
    assert!(DeflateEncoder::encode_bounded(&data[..12], 13, level).is_err());
    Ok(())
}

#[test]
fn single_stored_slice_checks_header_and_extent() {
    use zyl_codecs::bufread::DeflateDecoder;
    let mut data = vec![0xf9, 3, 0, 252, 255, 1, 2, 3];
    assert_eq!(DeflateDecoder::stored_slice(&data), Some(&data[5..]));
    for n in 0..data.len() {
        assert!(DeflateDecoder::stored_slice(&data[..n]).is_none());
    }
    for i in 0..5 {
        data[i] ^= 1;
        assert!(DeflateDecoder::stored_slice(&data).is_none());
        data[i] ^= 1;
    }
    data.push(4);
    assert!(DeflateDecoder::stored_slice(&data).is_none());
}

#[test]
fn short_zip_requires_exact_size_and_stream_end() -> Result<()> {
    use zyl_codecs::bufread::DeflateDecoder;
    let mut buffer = Vec::new();
    for size in [0, 1, 258, 32769, 65535, 65536, 65537, 131072] {
        for raw in [random(size, 81), vec![0x72; size]] {
            let mut packed = encode("deflate", &raw, 5)?;
            DeflateDecoder::decode_short(&packed, size, &mut buffer)?;
            assert!(buffer == raw);
            assert!(DeflateDecoder::decode_short(&packed, size + 1, &mut buffer).is_err());
            if size != 0 {
                assert!(DeflateDecoder::decode_short(&packed, size - 1, &mut buffer).is_err());
            }
            assert!(
                DeflateDecoder::decode_short(&packed[..packed.len() - 1], size, &mut buffer)
                    .is_err()
            );
            packed.push(0);
            assert!(DeflateDecoder::decode_short(&packed, size, &mut buffer).is_err());
        }
    }
    Ok(())
}

#[test]
fn stored_blocks_resume_across_the_output_window() -> Result<()> {
    use std::io::BufReader;
    use zyl_codecs::bufread::DeflateDecoder;
    let raw = random(3 * 65535, 88);
    let mut packed = Vec::new();
    for (i, block) in raw.chunks(65535).enumerate() {
        packed.extend([u8::from(i == 2), 255, 255, 0, 0]);
        packed.extend_from_slice(block);
    }
    for cap in [7, 8192, 131072] {
        let mut output = Vec::new();
        DeflateDecoder::new(BufReader::with_capacity(cap, &packed[..])).read_to_end(&mut output)?;
        assert!(output == raw);
    }
    packed.pop();
    assert!(
        DeflateDecoder::new(&packed[..])
            .read_to_end(&mut Vec::new())
            .is_err()
    );
    Ok(())
}

#[test]
fn reserved_length_codes_fail_in_both_readers() {
    use zyl_codecs::bufread::DeflateDecoder;
    for symbol in [286u16, 287] {
        // Фиксированный код после трёх бит BFINAL/BTYPE.
        let code = (0xc0 + (symbol - 280) as u8).reverse_bits();
        for n in [2, 16] {
            let mut stream = vec![0u8; n];
            stream[..2].copy_from_slice(&((u16::from(code) << 3) | 3).to_le_bytes());
            let mut reader = DeflateDecoder::new(&stream[..]);
            let mut data = Vec::new();
            let err = reader.read_to_end(&mut data).unwrap_err();
            assert!(err.to_string().contains("reserved DEFLATE code"));
            assert!(data.is_empty());
        }
    }
}

#[test]
fn deflate_word_copies_near_buffer_edges() -> Result<()> {
    use zyl_codecs::bufread::DeflateDecoder;
    // Копии по 8 и 16 байт должны оставлять ровно запрошенный префикс.
    // Соседние расстояния проверяют переход на перекрывающиеся ссылки.
    let mut buffer = Vec::new();
    for distance in [7, 8, 9, 15, 16, 17, 32] {
        let mut data = random(distance, 731);
        for len in 3..=18 {
            let start = data.len() - distance;
            for offset in 0..len {
                data.push(data[start + offset]);
            }
            data.extend(random(distance, len as u32 * 53));
        }
        let mut encoder =
            flate2::write::DeflateEncoder::new(Vec::new(), flate2::Compression::best());
        encoder.write_all(&data)?;
        let mut packed = encoder.finish()?;
        DeflateDecoder::decode_buffered(&packed, data.len(), &mut buffer)?;
        assert_eq!(buffer, data);
        packed.pop();
        assert!(DeflateDecoder::decode_buffered(&packed, data.len(), &mut buffer).is_err());
    }
    Ok(())
}

#[test]
fn buffered_deflate_leaves_trailer_intact() -> Result<()> {
    use std::io::{BufReader, Cursor};
    let mut raw = random(300, 419);
    raw.extend_from_within(..);
    raw.extend(vec![65; 90000]);
    raw.extend(random(31000, 414));
    let mut encoder = flate2::write::DeflateEncoder::new(Vec::new(), flate2::Compression::fast());
    encoder.write_all(&raw)?;
    let mut packed = encoder.finish()?;
    let trailer = *b"next ZIP entry";
    packed.extend(trailer);
    for capacity in [1, 7, 8, 9, 10, 13, 15, 16, 17, 23, 31, 257, 65536] {
        let reader = BufReader::with_capacity(capacity, Cursor::new(&packed));
        let mut decoder = zyl_codecs::bufread::DeflateDecoder::new(reader);
        let mut actual = Vec::new();
        decoder.read_to_end(&mut actual)?;
        assert!(actual == raw);
        let mut rest = Vec::new();
        decoder.into_inner().read_to_end(&mut rest)?;
        assert_eq!(rest, trailer);
    }
    Ok(())
}

#[test]
fn short_period_and_wrapping_positions() -> Result<()> {
    for period in [1, 7, 64, 96, 97, 4095] {
        let pattern = random(period, 771);
        let mut raw: Vec<_> = pattern.iter().copied().cycle().take(262_149).collect();
        for cut in [None, Some(65_536), Some(131_071)] {
            if let Some(index) = cut {
                raw[index] ^= 0xff;
            }
            let packed = encode("deflate", &raw, 5)?;
            let mut reference = Vec::new();
            flate2::read::DeflateDecoder::new(&packed[..]).read_to_end(&mut reference)?;
            assert!(raw == reference);
            assert!(decode("deflate", &packed, raw.len())? == raw);
        }
    }
    Ok(())
}

#[test]
fn mixed_binary_matches_across_windows() -> Result<()> {
    // Похожие записи имеют общий префикс и разную длину продолжения.
    // Переходы через 32 КиБ и 1 МиБ проверяют срок жизни сохранённого совпадения.
    let mut raw = Vec::new();
    let pool = random(2048, 41);
    for i in 0..30000usize {
        let start = (i * 17) % 512;
        raw.extend_from_slice(&pool[start..start + 8 + (i % 59)]);
        raw.extend_from_slice(&(i as u32).to_le_bytes());
    }
    let packed = encode("deflate", &raw, 5)?;
    let mut reference = Vec::new();
    flate2::read::DeflateDecoder::new(&packed[..]).read_to_end(&mut reference)?;
    assert!(reference == raw);
    assert!(decode("deflate", &packed, raw.len())? == raw);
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
