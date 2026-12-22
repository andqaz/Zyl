//! Проверяет границы блоков ZYL, словарные ссылки RFC 7932 и обработку
//! повреждённых потоков без обращения к эталонному кодеку во время теста.
use zyl_codecs::brotli::{compress, decompress};

// Независимый поток Brotli quality 11, использующий встроенный словарь.
const STREAM: &[u8] = &[
    27, 215, 4, 128, 37, 0, 26, 152, 96, 132, 49, 108, 91, 70, 40, 151, 129, 113, 217, 27, 133,
    188, 194, 169, 176, 0,
];

#[test]
fn reference_dictionary_and_limits() {
    let text = b"International compression dictionary development applications ".repeat(20);
    assert_eq!(decompress(STREAM, text.len()).unwrap(), text);
    assert!(decompress(STREAM, text.len() - 1).is_err());
    for n in 0..STREAM.len() {
        assert!(decompress(&STREAM[..n], text.len()).is_err());
    }
    let mut trailing = STREAM.to_vec();
    trailing.push(0);
    assert!(decompress(&trailing, text.len()).is_err());
}

#[test]
fn block_boundaries() {
    let mut seed = 731u32;
    let bytes: Vec<u8> = (0..=1 << 20)
        .map(|_| {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            seed as u8
        })
        .collect();
    assert!(compress(&bytes, 9).is_err());
    for n in [0, 1, 3, 4, 65_535, 65_536, 65_537, 1 << 20] {
        for data in [&bytes[..n], &vec![42; n][..]] {
            let frame = compress(data, 9).unwrap();
            assert_eq!(decompress(&frame, n).unwrap(), data);
        }
    }
}

#[test]
fn mutations_remain_bounded() {
    for i in 0..STREAM.len() * 8 {
        let mut frame = STREAM.to_vec();
        frame[i / 8] ^= 1 << (i % 8);
        // Brotli не содержит контрольной суммы, изменённый поток может быть допустим.
        if let Ok(bytes) = decompress(&frame, 4096) {
            assert!(bytes.len() <= 4096);
        }
    }
}

#[test]
fn raw_middle_with_history_across_blocks() {
    let head = b"event=archive name=items.zip status=created\n".repeat(640);
    let mut input = head.clone();
    let mut state = 1234567u32;
    for _ in 0..65536 {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        input.push(state as u8);
    }
    input.extend_from_slice(&head);
    let frame = compress(&input, 9).unwrap();
    assert!(frame.len() < 66000);
    // Первый метаблок не последний. Фрагмент после шума использует старую историю.
    assert_eq!(frame[0] & 16, 0);
    assert_eq!(decompress(&frame, input.len()).unwrap(), input);
}
