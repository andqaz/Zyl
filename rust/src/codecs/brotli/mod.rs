//! Независимые потоки Brotli для плотных блоков ZYL (RFC 7932).
//! Размер результата ограничен вызывающим кодом до начала распаковки.
mod bits;
mod encode;
mod write_tree;
pub use encode::compress;
mod decode;
mod dictionary;
mod prefix;
pub use decode::decompress;
use std::io;
fn invalid() -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, "invalid Brotli stream")
}
const INSERT: [usize; 24] = [
    0, 1, 2, 3, 4, 5, 6, 8, 10, 14, 18, 26, 34, 50, 66, 98, 130, 194, 322, 578, 1090, 2114, 6210,
    22594,
];
const COPY: [usize; 24] = [
    2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 14, 18, 22, 30, 38, 54, 70, 102, 134, 198, 326, 582, 1094, 2118,
];
const GROUPS: [(usize, usize); 11] = [
    (0, 0),
    (0, 8),
    (0, 0),
    (0, 8),
    (8, 0),
    (8, 8),
    (0, 16),
    (16, 0),
    (8, 16),
    (16, 8),
    (16, 16),
];
fn extra(bases: &[usize; 24], i: usize) -> usize {
    if i == 23 {
        24
    } else {
        (bases[i + 1] - bases[i]).ilog2() as usize
    }
}
const ORDER: [usize; 18] = [1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15];
