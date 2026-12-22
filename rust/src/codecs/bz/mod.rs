//! Потоки BZip2. Кодек разделяет кадры, блочное преобразование и энтропийные
//! таблицы. Вход не обязан поддерживать позиционирование.
mod decode;
mod encode;
mod sort;
mod tables;
pub use decode::Decoder;
pub use encode::Encoder;
use std::io;
const BLOCK: u64 = 0x314159265359;
const END: u64 = 0x177245385090;
const GROUP: usize = 50;
fn invalid() -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, "invalid BZip2 stream")
}
const CRC: [u32; 256] = {
    let mut table = [0; 256];
    let mut i = 0;
    while i < 256 {
        let mut x = (i as u32) << 24;
        let mut n = 0;
        while n < 8 {
            x = if x >> 31 != 0 {
                (x << 1) ^ 0x04c11db7
            } else {
                x << 1
            };
            n += 1
        }
        table[i] = x;
        i += 1
    }
    table
};
fn update(crc: u32, v: u8) -> u32 {
    (crc << 8) ^ CRC[((crc >> 24) as u8 ^ v) as usize]
}
fn move_front<T: Copy>(list: &mut [T], at: usize) -> T {
    let value = list[at];
    if at > 0 {
        list.copy_within(..at, 1);
        list[0] = value
    }
    value
}
