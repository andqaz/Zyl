//! Регрессия 32-битных счётчиков потоковых кодеков. Генератор и проверка
//! работают порциями, в памяти остаётся только компактный сжатый поток.
use std::io::{self, Read, Write};
use zyl_codecs::{compress, decompress};

const SIZE: u64 = (1 << 32) + 137;

#[derive(Default)]
struct Verify(u64);

impl Write for Verify {
    fn write(&mut self, bytes: &[u8]) -> io::Result<usize> {
        assert!(bytes.iter().all(|&b| b == 0x6d));
        self.0 += bytes.len() as u64;
        Ok(bytes.len())
    }

    fn flush(&mut self) -> io::Result<()> {
        Ok(())
    }
}

#[test]
#[ignore = "processes more than 12 GiB, run in release mode"]
fn stream_past_u32() {
    for kind in ["gz", "lzma", "xz"] {
        let mut packed = Vec::new();
        compress(kind, io::repeat(0x6d).take(SIZE), &mut packed, 5).unwrap();
        let mut verified = Verify::default();
        decompress(kind, packed.as_slice(), &mut verified, SIZE).unwrap();
        assert_eq!(verified.0, SIZE);
        println!("{kind}: {SIZE} bytes verified, {} compressed", packed.len());
    }
}
