//! Читатель четырёх потоков BCJ2 для архивов 7z. Диапазонный кодер
//! определяет адреса в отдельных потоках CALL и JMP. Хвост адреса может
//! переходить через границу выходного буфера и даже отдельного файла.
use super::range::{Decoder, Range};
use std::io::{self, BufRead, BufReader, ErrorKind, Read};

/// Восстанавливает x86-код до заявленного размера блока.
pub struct Bcj2Reader<R> {
    main: BufReader<R>,
    calls: BufReader<R>,
    jumps: BufReader<R>,
    control: Decoder<BufReader<R>>,
    probabilities: [u16; 258],
    left: u64,
    position: u32,
    previous: u8,
    address: [u8; 4],
    cursor: usize,
}
impl<R: Read> Bcj2Reader<R> {
    /// Проверяет состав и начало диапазонного потока до выдачи первого байта.
    pub fn new(streams: Vec<R>, left: u64) -> io::Result<Self> {
        let [main, calls, jumps, control]: [R; 4] = streams
            .try_into()
            .map_err(|_| io::Error::new(ErrorKind::InvalidData, "BCJ2 requires four inputs"))?;
        Ok(Self {
            main: BufReader::with_capacity(left.clamp(8192, 65536) as usize, main),
            calls: BufReader::new(calls),
            jumps: BufReader::new(jumps),
            control: Decoder::new(BufReader::new(control)).map_err(io::Error::other)?,
            probabilities: [1024; 258],
            left,
            position: 0,
            previous: 0,
            address: [0; 4],
            cursor: 4,
        })
    }
    fn branch(&mut self, index: usize) -> io::Result<()> {
        if self
            .control
            .bit(&mut self.probabilities[index], 0)
            .map_err(io::Error::other)?
            != 0
        {
            if self.left < 4 {
                return Err(io::Error::new(
                    ErrorKind::InvalidData,
                    "BCJ2 address beyond output",
                ));
            }
            let source = if index >= 2 {
                &mut self.calls
            } else {
                &mut self.jumps
            };
            source.read_exact(&mut self.address)?;
            let pc = self.position.wrapping_add(4);
            self.address = u32::from_be_bytes(self.address)
                .wrapping_sub(pc)
                .to_le_bytes();
            self.cursor = 0;
        }
        Ok(())
    }
}
impl<R: Read> Read for Bcj2Reader<R> {
    fn read(&mut self, out: &mut [u8]) -> io::Result<usize> {
        let n = self.left.min(out.len() as u64) as usize;
        let mut emitted = 0;
        while emitted < n {
            // Возвращаем восстановленные адреса даже если вызывающий
            // читает по одному байту. Основной поток читаем целыми сериями.
            if self.cursor < 4 {
                let count = (4 - self.cursor).min(n - emitted);
                out[emitted..emitted + count]
                    .copy_from_slice(&self.address[self.cursor..self.cursor + count]);
                self.cursor += count;
                self.previous = self.address[self.cursor - 1];
                emitted += count;
                self.position = self.position.wrapping_add(count as u32);
                self.left -= count as u64;
                continue;
            }
            let buf = self.main.fill_buf()?;
            if buf.is_empty() {
                return Err(io::Error::new(ErrorKind::UnexpectedEof, "BCJ2 main"));
            }
            let available = buf.len().min(n - emitted);
            let mut count = 0;
            let mut decision = None;
            let mut prev = self.previous;
            for &byte in &buf[..available] {
                count += 1;
                let context = match byte {
                    0xe8 => 2 + usize::from(prev),
                    0xe9 => 1,
                    0x80..=0x8f if prev == 0x0f => 0,
                    _ => {
                        prev = byte;
                        continue;
                    }
                };
                decision = Some(context);
                break;
            }
            out[emitted..emitted + count].copy_from_slice(&buf[..count]);
            self.previous = buf[count - 1];
            self.main.consume(count);
            self.position = self.position.wrapping_add(count as u32);
            self.left -= count as u64;
            emitted += count;
            if let Some(index) = decision {
                self.branch(index)?
            }
        }
        if self.left == 0 && !self.control.done() {
            return Err(io::Error::new(
                ErrorKind::InvalidData,
                "BCJ2 control termination",
            ));
        }
        Ok(n)
    }
}
