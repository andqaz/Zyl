//! Контейнер UDIF без повторного сжатия. Карта blkx описывает один
//! непрерывный образ Joliet и содержит CRC данных, вычисленную при записи.
use aes_gcm::aead::{OsRng, rand_core::RngCore};
use anyhow::{Result, ensure};
use byteorder::{BigEndian as Be, ByteOrder};
use std::{
    io::{self, Write},
    path::Path,
};
struct Data<'a, W> {
    out: &'a mut W,
    len: u64,
    crc: zyl_codecs::crc32::Hasher,
}
impl<W: Write> Write for Data<'_, W> {
    fn write(&mut self, buf: &[u8]) -> io::Result<usize> {
        let n = self.out.write(buf)?;
        self.len += n as u64;
        self.crc.update(&buf[..n]);
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        self.out.flush()
    }
}
fn encoded(data: &[u8]) -> String {
    const DICT: &[u8] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::new();
    for chunk in data.chunks(3) {
        let mut word = [0; 4];
        word[1..1 + chunk.len()].copy_from_slice(chunk);
        for i in 0..4 {
            let value = (u32::from_be_bytes(word) >> (18 - i * 6)) & 63;
            out.push(if i > chunk.len() {
                '='
            } else {
                DICT[value as usize] as char
            });
        }
    }
    out
}
pub(super) fn write(src: &Path, out: &mut impl Write) -> Result<()> {
    let mut data = Data {
        out,
        len: 0,
        crc: zyl_codecs::crc32::Hasher::new(),
    };
    super::iso::write(src, &mut data)?;
    let size = data.len;
    let crc = data.crc.finalize();
    ensure!(size.is_multiple_of(512));
    let sectors = size / 512;
    let mut map = [0; 284];
    map[..4].copy_from_slice(b"mish");
    for (at, n) in [
        (4, 1),
        (36, u32::MAX),
        (64, 2),
        (68, 32),
        (72, crc),
        (200, 2),
        (204, 1),
        (244, u32::MAX),
    ] {
        Be::write_u32(&mut map[at..], n)
    }
    for (at, n) in [(16, sectors), (220, sectors), (236, size), (252, sectors)] {
        Be::write_u64(&mut map[at..], n)
    }
    let xml = format!(
        r#"<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>resource-fork</key><dict><key>blkx</key><array><dict><key>Attributes</key><string>0x0050</string><key>ID</key><string>-1</string><key>Name</key><string>whole disk (ISO9660)</string><key>Data</key><data>{}</data></dict></array></dict></dict></plist>"#,
        encoded(&map)
    );
    let mut trailer = [0; 512];
    trailer[..4].copy_from_slice(b"koly");
    OsRng
        .try_fill_bytes(&mut trailer[64..80])
        .map_err(|e| anyhow::anyhow!("{e}"))?;
    for (at, n) in [
        (4, 4),
        (8, 512),
        (12, 1),
        (56, 1),
        (60, 1),
        (80, 2),
        (84, 32),
        (88, crc),
        (352, 2),
        (356, 32),
        (360, zyl_codecs::crc32::hash(&map[72..76])),
        (488, 2),
    ] {
        Be::write_u32(&mut trailer[at..], n)
    }
    for (at, n) in [
        (32, size),
        (216, size),
        (224, xml.len() as u64),
        (492, sectors),
    ] {
        Be::write_u64(&mut trailer[at..], n)
    }
    out.write_all(xml.as_bytes())?;
    out.write_all(&trailer)?;
    Ok(())
}
