//! Передаёт крупные записи RAR4/5 из распаковщика в общий Read-приёмник.
//! Сохраняет хвост словаря для LZ, сверяет CRC до подтверждения результата.

use anyhow::{Result, ensure};
use std::io::{self, Read, Write};

use std::sync::mpsc::{Receiver, SyncSender, sync_channel};
pub(super) const BATCH: usize = 2 << 20;
const CHUNK: usize = 256 << 10;

pub(super) struct Output<'a> {
    pub sent: usize,
    pub start: usize,
    pub end: usize,
    pub window: usize,
    pub writer: Option<&'a mut dyn Write>,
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
        if pending.is_empty() {
            w.write_all(bytes)?
        } else {
            let mut filtered = bytes.to_vec();
            for f in pending.iter().filter(|f| f.start < end) {
                f.apply_at(&mut filtered, self.sent)?;
            }
            pending.retain(|f| f.start >= end);
            w.write_all(&filtered)?;
        }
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
struct Sender(SyncSender<Vec<u8>>);
impl Write for Sender {
    fn write(&mut self, buf: &[u8]) -> io::Result<usize> {
        let n = buf.len().min(CHUNK);
        if n > 0 {
            self.0
                .send(buf[..n].to_vec())
                .map_err(|_| io::ErrorKind::BrokenPipe)?;
        }
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        Ok(())
    }
}
struct Checked {
    reader: Receiver<Vec<u8>>,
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
            self.block = next;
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
    produce: impl FnOnce(&mut dyn Write) -> Result<()> + Send,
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
