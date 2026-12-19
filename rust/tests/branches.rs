//! Проверяет симметрию BCJ при разном разбиении потока и переносе
//! позиции через границу 4 ГиБ. Читатель получает короткие порции.
use std::io::{self, Read, Write};
use zyl_codecs::branch::{Arch, Stream, Writer};

struct Fragments<'a>(&'a [u8], usize);
impl Read for Fragments<'_> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        let n = b.len().min(self.1);
        self.0.read(&mut b[..n])
    }
}

#[test]
fn cross_boundaries() {
    let mut seed = 149u32;
    let mut input: Vec<_> = (0..131079)
        .map(|_| {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            seed as u8
        })
        .collect();
    for part in input.as_chunks_mut::<257>().0 {
        part[..10].copy_from_slice(&[0xe8, 0xe9, 0, 0, 0xff, 0, 0xe9, 0, 0, 0]);
    }
    for arch in [
        Arch::X86,
        Arch::Arm,
        Arch::Arm64,
        Arch::Thumb,
        Arch::Ppc,
        Arch::Ia64,
        Arch::Sparc,
        Arch::RiscV,
    ] {
        let mut writer = Writer::new(Vec::new(), arch);
        for part in input.chunks(37) {
            writer.write_all(part).unwrap();
        }
        let packed = writer.finish().unwrap();
        let mut restored = Vec::new();
        Stream::new(Fragments(&packed, 3), arch, 0, false)
            .read_to_end(&mut restored)
            .unwrap();
        assert!(restored == input, "fragmented {arch:?}");
        let address = u32::MAX - 65535;
        let mut transformed = Stream::new(&input[..], arch, address, true);
        restored.clear();
        Stream::new(&mut transformed, arch, address, false)
            .read_to_end(&mut restored)
            .unwrap();
        assert!(restored == input, "wrap {arch:?}");
    }
}

#[test]
fn malformed_headers() {
    let mut prefix = [0; 128];
    prefix[..2].copy_from_slice(b"MZ");
    for offset in [0, 126, 128, u32::MAX] {
        prefix[60..64].copy_from_slice(&offset.to_le_bytes());
        assert_eq!(Arch::detect(&prefix), None);
    }
}
