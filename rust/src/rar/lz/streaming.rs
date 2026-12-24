//! Ограниченная распаковка RAR5. Хранит недавний словарь и ещё не выданный
//! участок. Фильтры применяются к выходной копии, не меняя байты для ссылок LZ.
use super::{Bits, Decoder};
use crate::rar::output::BATCH;
use anyhow::{Result, ensure};
use std::io::{Read, Take, Write};

pub(super) struct Cursor<'a> {
    pub start: usize,
    pub sent: usize,
    pub threshold: usize,
    pub size: usize,
    pub window: usize,
    writer: Option<&'a mut dyn Write>,
}
impl<'a> Cursor<'a> {
    pub fn new(
        size: usize,
        window: usize,
        start: usize,
        writer: Option<&'a mut dyn Write>,
    ) -> Self {
        Self {
            size,
            window,
            start,
            sent: 0,
            threshold: if writer.is_some() { BATCH } else { usize::MAX },
            writer,
        }
    }
}

impl Decoder {
    pub(super) fn emit(&mut self, out: &mut Cursor, finish: bool) -> Result<()> {
        crate::control::checkpoint()?;
        let available = out.sent + self.history.len() - out.start;
        let count = self
            .filters
            .partition_point(|f| f.start + f.size <= available);
        let end = self
            .filters
            .get(count)
            .map_or(available, |f| available.min(f.start));
        ensure!(
            !finish || count == self.filters.len(),
            "incomplete RAR filter"
        );
        let split = out.start + end - out.sent;
        let bytes = &self.history[out.start..split];
        let writer = out
            .writer
            .as_mut()
            .ok_or_else(|| anyhow::anyhow!("missing RAR stream"))?;
        if count == 0 {
            writer.write_all(bytes)?;
        } else {
            let mut chunk = bytes.to_vec();
            for filter in self.filters.drain(..count) {
                filter.apply_at(&mut chunk, out.sent)?;
            }
            writer.write_all(&chunk)?;
        }
        out.sent = end;
        out.start = split;
        // Не сдвигаем весь словарь при каждом заполнении маленького блока.
        let remove = split.saturating_sub(out.window);
        if remove >= BATCH.min(out.window.max(1)) {
            self.history.copy_within(remove.., 0);
            self.history.truncate(self.history.len() - remove);
            out.start -= remove;
        }
        out.threshold = self.history.len() + BATCH;
        Ok(())
    }

    pub(in crate::rar) fn stream(
        &mut self,
        mut src: Take<impl Read>,
        size: usize,
        window: usize,
        solid: bool,
        writer: &mut dyn Write,
        encrypted: bool,
    ) -> Result<()> {
        self.begin_member(window, solid);
        let mut cursor = Cursor::new(size, window, self.history.len(), Some(writer));
        let mut packed = Vec::new();
        self.history
            .try_reserve_exact(window - self.history.len() + BATCH * 2 + 8192)?;
        loop {
            crate::control::checkpoint()?;
            let mut prefix = [0; 5];
            src.read_exact(&mut prefix[..2])?;
            let n = super::length_bytes(prefix[0])?;
            src.read_exact(&mut prefix[2..2 + n])?;
            let len = super::block_length(&prefix[..n + 2])?;
            ensure!(len as u64 <= src.limit(), "short RAR block");
            packed.resize(len, 0);
            src.read_exact(&mut packed)?;
            self.block(prefix[0], &packed, &mut cursor)?;
            if prefix[0] & 64 != 0 {
                break;
            }
        }
        if encrypted && src.limit() < 16 {
            let mut pad = [0u8; 16];
            let n = src.limit() as usize;
            src.read_exact(&mut pad[..n])?;
        }
        ensure!(
            src.limit() == 0 && cursor.sent + self.history.len() - cursor.start == size,
            "invalid RAR stream size"
        );
        self.emit(&mut cursor, true)
    }

    pub(super) fn block(&mut self, flags: u8, packed: &[u8], out: &mut Cursor) -> Result<()> {
        let mut b = Bits::new(packed, (flags & 7) as usize + 1)?;
        if flags & 128 != 0 {
            self.tables.parse(&mut b, true, false)?;
        }
        if self.standalone && out.size <= BATCH {
            self.commands::<true>(&mut b, out)
        } else {
            self.commands::<false>(&mut b, out)
        }
    }
}
