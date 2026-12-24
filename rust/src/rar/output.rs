//! Передаёт крупные записи RAR4/5 из распаковщика в общий Read-приёмник.
//! Сохраняет хвост словаря для LZ, сверяет CRC до подтверждения результата.

use anyhow::{Result, ensure};
use std::io::{self, Read, Write};

use std::sync::mpsc::{Receiver, SyncSender, sync_channel};
pub(super) const BATCH: usize = 2 << 20;
const CHUNK: usize = 256 << 10;

/// Передаёт буфер фильтрам без копирования только для независимого файла.
/// Для Solid история должна хранить исходные байты до применения фильтров.
pub(super) fn member_bytes(
    history: &mut Vec<u8>,
    start: usize,
    end: usize,
    standalone: bool,
) -> Vec<u8> {
    if standalone && start == 0 {
        history.truncate(end);
        std::mem::take(history)
    } else {
        history[start..end].to_vec()
    }
}

pub(super) struct Output<'a> {
    pub sent: usize,
    pub start: usize,
    pub end: usize,
    pub window: usize,
    pub writer: Option<&'a mut Sender>,
}
impl Output<'_> {
    /// Фильтры работают с копией. История LZ всегда содержит исходные байты.
    pub fn flush_block(
        &mut self,
        history: &mut Vec<u8>,
        pending: &mut Vec<super::lz::Filter>,
    ) -> Result<()> {
        if history.len() < self.start + BATCH {
            return Ok(());
        }
        let Some(w) = self.writer.as_mut() else {
            return Ok(());
        };
        crate::control::checkpoint()?;
        let mut end = self.sent + history.len() - self.start;
        // Цепочку перекрывающихся фильтров нельзя разрезать при сбросе.
        loop {
            let old = end;
            for f in pending.iter() {
                if f.start < end && f.start + f.size > end {
                    end = f.start;
                }
            }
            if end == old {
                break;
            }
        }
        ensure!(end > self.sent, "RAR4 filter chain too long");
        let split = self.start + end - self.sent;
        let bytes = &history[self.start..split];
        // Передаём снимок словаря и команды целиком. Получатель выполняет
        // фильтры параллельно с декодированием следующего блока LZ.
        let filters = pending.extract_if(.., |f| f.start < end).collect();
        w.send(Block {
            bytes: bytes.to_vec(),
            filters,
        })?;
        self.sent = end;
        let shift = split.saturating_sub(self.window);
        history.copy_within(shift.., 0);
        history.truncate(history.len() - shift);
        self.start = split - shift;
        self.end -= shift;
        Ok(())
    }
}

// Один блок может ждать записи. При ошибке приёмника канал закрывается,
// поэтому декодер не останется ждать освобождения очереди.
struct Block {
    bytes: Vec<u8>,
    filters: Vec<super::lz::Filter>,
}

pub(super) struct Sender(SyncSender<Block>);
impl Sender {
    fn send(&self, block: Block) -> io::Result<()> {
        self.0
            .send(block)
            .map_err(|_| io::ErrorKind::BrokenPipe.into())
    }
}
impl Write for Sender {
    fn write(&mut self, buf: &[u8]) -> io::Result<usize> {
        let n = buf.len().min(CHUNK);
        if n > 0 {
            self.send(Block {
                bytes: buf[..n].to_vec(),
                filters: Vec::new(),
            })?;
        }
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        Ok(())
    }
}
struct Checked {
    reader: Receiver<Block>,
    block: Vec<u8>,
    pos: usize,
    hash: zyl_codecs::crc32::Hasher,
    digest: Option<super::blake2sp::Hasher>,
    count: u64,
}
impl Read for Checked {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        if buf.is_empty() {
            return Ok(0);
        }
        if self.pos == self.block.len() {
            let Ok(next) = self.reader.recv() else {
                return Ok(0);
            };
            // Смещение считаем по уже принятым данным. CRC и выдача
            // возможны только после успешного применения всей цепочки.
            let mut bytes = next.bytes;
            for filter in next.filters {
                filter
                    .apply_at(&mut bytes, self.count as usize)
                    .map_err(|error| io::Error::new(io::ErrorKind::InvalidData, error))?;
            }
            self.block = bytes;
            self.pos = 0;
            self.hash.update(&self.block);
            if let Some(h) = &mut self.digest {
                h.update(&self.block)
            }
            self.count += self.block.len() as u64;
        }
        let n = (self.block.len() - self.pos).min(buf.len());
        buf[..n].copy_from_slice(&self.block[self.pos..self.pos + n]);
        self.pos += n;
        Ok(n)
    }
}
pub(super) fn stream(
    size: usize,
    check: super::large::Check<'_>,
    produce: impl FnOnce(&mut Sender) -> Result<()> + Send,
    accept: impl FnOnce(&mut dyn Read) -> Result<()>,
) -> Result<()> {
    let (tx, reader) = sync_channel(1);
    std::thread::scope(|scope| -> Result<()> {
        let handle = std::thread::Builder::new().spawn_scoped(scope, move || -> Result<()> {
            let mut writer = Sender(tx);
            produce(&mut writer)
        })?;
        let mut input = Checked {
            reader,
            block: Vec::new(),
            pos: 0,
            hash: zyl_codecs::crc32::Hasher::new(),
            digest: check.entry.digest.map(|_| super::blake2sp::Hasher::new()),
            count: 0,
        };
        let result = accept(&mut input).and_then(|_| {
            io::copy(&mut input, &mut io::sink())?;
            ensure!(input.count == size as u64, "RAR size mismatch");
            check.verify(input.hash.clone().finalize(), input.digest.take())
        });
        drop(input);
        let producer = handle
            .join()
            .map_err(|_| anyhow::anyhow!("RAR worker failed"))?;
        // При отказе файловой системы закрытие очереди вторично. Возвращаем
        // настоящую ошибку записи, а не сообщение о разрыве канала.
        if let Err(error) = producer
            && !error
                .downcast_ref::<io::Error>()
                .is_some_and(|e| e.kind() == io::ErrorKind::BrokenPipe)
        {
            return Err(error);
        }
        result
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::rar::lz::Filter;

    fn input() -> (Sender, Checked) {
        let (tx, reader) = sync_channel(1);
        (
            Sender(tx),
            Checked {
                reader,
                block: Vec::new(),
                pos: 0,
                count: 0,
                hash: zyl_codecs::crc32::Hasher::new(),
                digest: None,
            },
        )
    }

    #[test]
    fn queued_filters_use_absolute_offsets_before_crc() {
        let (mut sender, mut stream) = input();
        sender.write_all(&[1, 2]).unwrap();
        let mut prefix = [0; 2];
        stream.read_exact(&mut prefix).unwrap();
        sender
            .send(Block {
                bytes: vec![1, 2, 3],
                filters: vec![Filter::legacy(2, 3, 0, [1, 0])],
            })
            .unwrap();
        drop(sender);
        let mut result = Vec::new();
        stream.read_to_end(&mut result).unwrap();
        assert_eq!(result, [255, 253, 250]);
        assert_eq!(
            stream.hash.finalize(),
            zyl_codecs::crc32::hash(&[1, 2, 255, 253, 250])
        );
    }

    #[test]
    fn invalid_filter_does_not_publish_a_partial_block() {
        let (sender, mut stream) = input();
        sender
            .send(Block {
                bytes: vec![1, 2, 3],
                filters: vec![Filter::legacy(0, 3, 5, [0, 0])],
            })
            .unwrap();
        let mut result = [7; 3];
        assert_eq!(
            stream.read(&mut result).unwrap_err().kind(),
            io::ErrorKind::InvalidData
        );
        assert_eq!(result, [7; 3]);
        assert_eq!(stream.count, 0);
    }
}
