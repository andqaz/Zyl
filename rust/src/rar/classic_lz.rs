//! Команды LZ RAR 4 и состояние Solid между соседними записями.
//! Декодирование прекращается до выдачи данных при неизвестном фильтре.
use super::huffman::{Bits, Tables};
use anyhow::{Result, ensure};
pub(super) fn extra(b: &mut Bits, slot: usize) -> Result<usize> {
    if slot < 8 {
        return Ok(slot);
    }
    let bits = slot / 4 - 1;
    Ok(((4 + (slot & 3)) << bits) + b.get(bits)?)
}
fn range(sym: usize) -> (usize, usize) {
    if sym < 4 {
        return (sym, 0);
    }
    let bits = if sym < 34 {
        sym / 2 - 1
    } else if sym < 48 {
        16
    } else {
        18
    };
    let base = if sym < 34 {
        (2 + (sym & 1)) << bits
    } else if sym < 48 {
        (sym - 32) << 16
    } else {
        (sym - 44) << 18
    };
    (base, bits)
}
#[derive(Debug)]
pub(super) struct Extension;
impl std::fmt::Display for Extension {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.write_str("RAR4 PPMd or VM filter")
    }
}
impl std::error::Error for Extension {}
#[derive(Default)]
pub(super) struct State {
    /// У единственного файла нет следующей записи Solid, которой нужен словарь.
    pub(super) standalone: bool,
    history: Vec<u8>,
    tables: Tables,
    offsets: [usize; 4],
    last: usize,
    prev: usize,
    repeats: usize,
    reuse: bool,
    extension: bool,
    ppm: Option<super::ppm::Model>,
    filters: super::classic_filters::Programs,
}
impl State {
    pub(super) fn decode(
        &mut self,
        src: &[u8],
        len: usize,
        window: usize,
        solid: bool,
    ) -> Result<Vec<u8>> {
        self.decode_to(Bits::new(src, 8)?, len, window, solid, None)
    }
    pub(super) fn decode_to(
        &mut self,
        mut b: Bits<'_>,
        len: usize,
        window: usize,
        solid: bool,
        writer: Option<&mut super::output::Sender>,
    ) -> Result<Vec<u8>> {
        let standalone = self.standalone && writer.is_none() && len <= super::output::BATCH;
        if !solid {
            *self = Self::default()
        }
        if self.extension {
            return Err(Extension.into());
        }
        let mut pending = Vec::new();
        let mut excess = 0;
        let mut work = 0;

        let tables = &mut self.tables;
        let mut offsets = self.offsets;
        let mut last = self.last;
        let out = &mut self.history;
        if out.len() > window {
            let off = out.len() - window;
            out.copy_within(off.., 0);
            out.truncate(window)
        }
        if writer.is_some() {
            // Допуск на одну команду LZ до следующего сброса блока.
            out.try_reserve_exact(window + super::output::BATCH + 1024)?;
        } else if standalone {
            out.try_reserve_exact(len)?;
        }
        let mut output = super::output::Output {
            sent: 0,
            start: out.len(),
            end: out.len() + len,
            window,
            writer,
        };
        let mut prev = self.prev;
        let mut repeats = self.repeats;
        loop {
            if !self.reuse {
                b.align();
                if b.get(1)? != 0 {
                    match super::ppm::block(
                        &mut self.ppm,
                        &mut b,
                        out,
                        &mut output,
                        &mut self.filters,
                        &mut pending,
                        &mut work,
                    ) {
                        Ok(true) => {
                            ensure!(out.len() == output.end);
                            self.offsets = offsets;
                            self.last = last;
                            let mut result = super::output::member_bytes(
                                out,
                                output.start,
                                output.end,
                                standalone,
                            );
                            for filter in pending {
                                filter.apply_at(&mut result, output.sent)?;
                            }
                            return Ok(result);
                        }
                        Ok(false) => continue,
                        Err(e) => {
                            self.extension = true;
                            return Err(e.context(format!("PPM at {}", out.len() - output.start)));
                        }
                    }
                }
                let delta = b.get(1)? != 0;
                tables.parse(&mut b, false, delta)?;
                repeats = 0;
                prev = 0;
            }
            self.reuse = false;
            loop {
                // Не вызываем обработчик вывода на каждый литерал.
                if out.len() >= output.start + super::output::BATCH && output.writer.is_some() {
                    output.flush_block(out, &mut pending)?;
                }
                // В ранних потоках конец файла может задаваться длиной
                // и нулевым дополнением в конце потока. CRC остаётся обязательной.
                let padded = out.len() == output.end && b.padding()?;
                let sym = if padded {
                    256
                } else {
                    tables.main.symbol(&mut b)?
                };
                ensure!(excess == 0 || sym == 256, "RAR4 data after final match");
                let (distance, n) = match sym {
                    0..=255 => {
                        ensure!(out.len() < output.end);
                        out.push(sym as u8);
                        continue;
                    }
                    256 => {
                        if !padded && b.get(1)? != 0 {
                            ensure!(excess == 0);
                            break;
                        }
                        self.reuse = !padded && b.get(1)? == 0;
                        ensure!(out.len() == output.end + excess);
                        self.prev = prev;
                        self.repeats = repeats;
                        self.last = last;
                        self.offsets = offsets;
                        let mut result =
                            super::output::member_bytes(out, output.start, output.end, standalone);
                        for filter in pending {
                            filter.apply_at(&mut result, output.sent)?;
                        }
                        return Ok(result);
                    }
                    257 => {
                        ensure!(pending.len() < 8192, "too many RAR4 filters");
                        match self.filters.read(
                            || Ok(b.get(8)? as u8),
                            output.sent + out.len() - output.start,
                            len,
                            &mut work,
                        ) {
                            Ok(filter) => pending.push(filter),
                            Err(e) => {
                                self.extension = true;
                                return Err(e);
                            }
                        }
                        continue;
                    }
                    258 => (offsets[0], last),
                    259..=262 => {
                        offsets[..=sym - 259].rotate_right(1);
                        let slot = tables.repeat.symbol(&mut b)?;
                        (offsets[0], extra(&mut b, slot)? + 2)
                    }
                    263..=270 => {
                        let i = sym - 263;
                        let distance = [0, 4, 8, 16, 32, 64, 128, 192][i]
                            + 1
                            + b.get([2, 2, 3, 4, 5, 6, 6, 6][i])?;
                        offsets.rotate_right(1);
                        offsets[0] = distance;
                        (distance, 2)
                    }
                    _ => {
                        let len = 3 + extra(&mut b, sym - 271)?;
                        let slot = tables.distance.symbol(&mut b)?;
                        let (base, bits) = range(slot);
                        let low = if slot > 9 {
                            let high = b.get(bits - 4)? << 4;
                            if repeats > 0 {
                                repeats -= 1
                            } else {
                                let value = tables.low.symbol(&mut b)?;
                                if value == 16 {
                                    repeats = 15
                                } else {
                                    prev = value
                                }
                            }
                            high + prev
                        } else {
                            b.get(bits)?
                        };
                        let distance = base + low + 1;
                        offsets.rotate_right(1);
                        offsets[0] = distance;
                        (
                            distance,
                            len + usize::from(distance >= 0x2000)
                                + usize::from(distance >= 0x40000),
                        )
                    }
                };
                ensure!(
                    n > 0 && distance != 0 && distance <= window && out.len() < output.end,
                    "invalid RAR4 match len={n} dist={distance} pos={} end={}",
                    out.len(),
                    output.end
                );
                // Недостающая часть начального словаря заполнена нулями.
                // Лишние байты последней ссылки остаются в истории Solid.
                excess = n.saturating_sub(output.end - out.len());
                ensure!(excess == 0 || output.writer.is_none());
                last = n;
                if distance >= n && distance <= out.len() {
                    let source = out.len() - distance;
                    out.extend_from_within(source..source + n);
                    continue;
                }
                let zeros = distance.saturating_sub(out.len()).min(n);
                out.resize(out.len() + zeros, 0);
                let p = out.len().saturating_sub(distance);
                let mut remaining = n - zeros;
                while remaining > 0 {
                    let chunk = remaining.min(out.len() - p);
                    out.extend_from_within(p..p + chunk);
                    remaining -= chunk
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::State;

    // Короткая запись testdir/test.txt из набора libarchive
    // test_read_format_rar_compress_best.rar, метод PPMd-H, порядок 8.
    const SAMPLE: &[u8] = &[
        0xa7, 0x18, 0x73, 0xef, 0x96, 0xd8, 0x4a, 0xce, 0x9d, 0x50, 0x33, 0x72, 0x6a, 0xf6, 0x2f,
        0x95, 0x24, 0x5d, 0x0f, 0x0f, 0xf4, 0xd7, 0x85, 0xbb, 0, 0, 0xbf, 0x88, 0x67, 0xf6, 0xa9,
        0xff, 0xd4,
    ];

    #[test]
    fn ppm_member_and_declared_length() {
        let mut state = State::default();
        assert_eq!(
            state.decode(SAMPLE, 20, 1 << 20, false).unwrap(),
            b"test text document\r\n"
        );
        for size in [0, 19, 21] {
            assert!(state.decode(SAMPLE, size, 1 << 20, false).is_err());
        }
    }

    #[test]
    fn ppm_truncated_and_missing_reset() {
        let mut state = State::default();
        for len in 0..20 {
            assert!(state.decode(&SAMPLE[..len], 20, 1 << 20, false).is_err());
        }
        let mut missing = SAMPLE.to_vec();
        missing[0] &= !32;
        assert!(
            State::default()
                .decode(&missing, 20, 1 << 20, false)
                .is_err()
        );
    }
}
