//! Поток PPMd7 с известным размером выхода. Не читает следующий
//! упакованный поток, проверяет начальный байт и завершение диапазона.
use super::{Model, Range};
use anyhow::{Result, ensure};
use std::io::{self, Read};

/// Декодирует один поток 7z, включая зависимые файлы Solid.
pub struct Reader<R> {
    input: R,
    model: Model,
    range: Range,
    left: u64,
}

impl<R: Read> Reader<R> {
    /// Проверяет свойства кодека, затем читает пять начальных байтов.
    pub fn new(mut input: R, props: &[u8], size: u64) -> Result<Self> {
        ensure!(
            props.len() == 5 && props[0] <= 64,
            "invalid PPMd7 properties"
        );
        let memory = u32::from_le_bytes(props[1..].try_into()?) as usize;
        let model = Model::checked(props[0] as usize, memory)?;
        let mut prefix = [0; 5];
        input.read_exact(&mut prefix)?;
        ensure!(prefix[0] == 0, "invalid PPMd7 prefix");
        let range = Range::seven(u32::from_be_bytes(prefix[1..].try_into()?))?;
        Ok(Self {
            input,
            model,
            range,
            left: size,
        })
    }
}
impl<R: Read> Read for Reader<R> {
    fn read(&mut self, dst: &mut [u8]) -> io::Result<usize> {
        let n = self.left.min(dst.len() as u64) as usize;
        let mut next = || {
            let mut byte = [0];
            self.input.read_exact(&mut byte)?;
            Ok(byte[0])
        };
        for v in &mut dst[..n] {
            *v = self
                .model
                .symbol(&mut next, &mut self.range)
                .map_err(io::Error::other)?;
        }
        self.left -= n as u64;
        if self.left == 0 && !self.range.finished() {
            return Err(io::Error::new(
                io::ErrorKind::InvalidData,
                "unfinished PPMd7 range",
            ));
        }
        Ok(n)
    }
}
