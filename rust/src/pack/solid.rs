//! Группировка небольших файлов внутри независимого кадра ZYL.
//! Писатель сообщает точные границы записей. Декодер Dense Columns
//! восстанавливает исходный поток без изменения смещений индекса.
use crate::blocks::BLOCK;
use byteorder::{ByteOrder, LittleEndian};
use std::io::{self, Write};

const MIN_ROWS: usize = 8;
const VARIABLE: u16 = 1 << 15;

struct Group {
    start: usize,
    end: usize,
    width: usize,
    count: usize,
}

#[derive(Default)]
pub(super) struct Layout(Vec<Group>);

/// Выбранное расположение данных и оценка полезности второго прохода.
pub(super) struct Candidate {
    pub(super) bytes: Vec<u8>,
    pub(super) decisive: bool,
}

impl Layout {
    /// Учитывает только полные записи текущего блока. Части файлов на
    /// границах остаются в исходном порядке между группами.
    pub(super) fn record(&mut self, start: usize, width: usize, size: u64) {
        if !(25..=4096).contains(&width) || size > BLOCK as u64 {
            return;
        }
        let end = start + width + size as usize;
        if end > BLOCK {
            return;
        }
        if let Some(last) = self.0.last_mut() {
            if last.end == start && last.width == width {
                last.count += 1;
                last.end = end;
                return;
            }
            if last.count < MIN_ROWS {
                self.0.pop();
            }
        }
        self.0.push(Group {
            start,
            end,
            width,
            count: 1,
        });
    }

    /// Собирает тела соседних записей подряд, без заголовков между ними.
    /// Не используем старший бит длины для обратного чтения: Go и Rust 0.21
    /// по-разному переносят этот бит в следующую строку разностей.
    pub(super) fn candidate(
        mut self,
        src: &[u8],
        level: i32,
        solid: bool,
    ) -> io::Result<Option<Candidate>> {
        self.0.retain(|g| g.count >= MIN_ROWS);
        let rows = self.0.iter().map(|g| g.count).sum::<usize>();
        if rows < if solid { MIN_ROWS } else { 64 } {
            return Ok(None);
        }
        let covered = self.0.iter().map(|g| g.end - g.start).sum::<usize>();
        let mut noise = 0usize;
        let mut boundaries = Vec::new();
        let mut data = vec![0; src.len()];
        let mut header = vec![2];
        header.extend((self.0.len() as u16).to_le_bytes());
        let (mut at, mut front) = (0, 0);
        for g in self.0 {
            let gap = g.start - at;
            data[front..front + gap].copy_from_slice(&src[at..g.start]);
            front += gap;
            at = g.start;
            header.extend((at as u32).to_le_bytes());
            header.extend((g.width as u16 | VARIABLE).to_le_bytes());
            header.extend((g.count as u16).to_le_bytes());
            let mut previous = [0u8; 4096];
            let columns = front;
            front += g.count * g.width;
            // Не смешиваем большие массивы временных меток с литералами
            // файлов: для них нужны разные распределения частот.
            if g.count * g.width >= 16 * 1024 {
                boundaries.push(columns);
                boundaries.push(front);
            }
            for row in 0..g.count {
                let fields = &src[at..at + g.width];
                at += g.width;
                let size = LittleEndian::read_u64(&fields[1..]) as usize;
                let payload = &src[at..at + size];
                at += size;
                if size >= 256 {
                    let mid = size / 2;
                    let symbols = payload[mid - 64..mid + 64]
                        .iter()
                        .fold(0u64, |mask, byte| mask | (1 << (byte & 63)));
                    if symbols.count_ones() >= 49 {
                        noise += size;
                    }
                }
                for (col, &value) in fields.iter().enumerate() {
                    data[columns + col * g.count + row] = value.wrapping_sub(previous[col]);
                    previous[col] = value;
                }
                data[front..front + size].copy_from_slice(payload);
                front += size;
            }
            debug_assert_eq!(at, g.end);
        }
        data[front..].copy_from_slice(&src[at..]);
        let strength = level.clamp(3, 9);
        // В двухпоточном Linux оставляем время для чтения файлов. В смешанных
        // блоках длинный поиск на участках шума редко приносит экономию.
        #[cfg(target_os = "linux")]
        let strength = if !solid
            && level <= 5
            && rayon::current_num_threads() <= 2
            && noise >= src.len() / 8
            && covered >= src.len() * 9 / 10
        {
            3
        } else {
            strength
        };
        let mut packed = zyl_codecs::zst::compress(&data, strength)?;
        if !boundaries.is_empty()
            && noise >= src.len() / 8
            && (cfg!(target_os = "macos") || level >= 7)
        {
            let separated = split_columns(&data, boundaries)?;
            if separated.len() < packed.len() {
                packed = separated;
            }
        }
        header.extend(packed);
        // Если результат близок к объёму шумных тел, то повторное сжатие
        // всего кадра обычно лишь занимает ядро. Для Solid оставляем поиск
        // по опорному кадру: даже случайные данные могут быть копиями.
        let decisive = !solid
            && level <= 5
            && covered >= src.len() * 9 / 10
            && header.len() < src.len() / 2
            && (header.len() <= src.len() / 64
                || (noise >= src.len() / 8
                    && header.len() >= noise
                    && header.len() - noise <= src.len() / 32));
        Ok(Some(Candidate {
            bytes: header,
            decisive,
        }))
    }
}

// Flush разделяет блоки внутри прежнего кадра, сохраняя общее окно Zstandard.
fn split_columns(data: &[u8], boundaries: Vec<usize>) -> io::Result<Vec<u8>> {
    let mut encoder = zyl_codecs::zst::Encoder::new(Vec::new(), 3)?;
    let mut offset = 0;
    for end in boundaries {
        if end > offset && end < data.len() {
            encoder.write_all(&data[offset..end])?;
            encoder.flush()?;
            offset = end;
        }
    }
    encoder.write_all(&data[offset..])?;
    encoder.finish()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn automatic_shortcut_keeps_explicit_search() {
        let mut src = Vec::new();
        let mut layout = Layout::default();
        for _ in 0..300 {
            layout.record(src.len(), 80, 1024);
            let start = src.len();
            src.resize(start + 80 + 1024, 0);
            src[start + 1..start + 9].copy_from_slice(&1024u64.to_le_bytes());
        }
        let automatic = layout.candidate(&src, 5, false).unwrap().unwrap();
        assert!(automatic.decisive);
        assert_eq!(
            crate::dense::restore(&automatic.bytes, src.len()).unwrap(),
            src
        );

        for (level, solid) in [(5, true), (9, false)] {
            let mut layout = Layout::default();
            for start in (0..src.len()).step_by(1104) {
                layout.record(start, 80, 1024);
            }
            assert!(
                !layout
                    .candidate(&src, level, solid)
                    .unwrap()
                    .unwrap()
                    .decisive
            );
        }
    }

    #[test]
    fn mixed_payloads_and_split_edges() {
        let mut layout = Layout::default();
        let mut src = vec![9; 53];
        for width in [70, 97, 256] {
            for size in [0usize, 3, 1024, 512].into_iter().cycle().take(40) {
                let start = src.len();
                layout.record(start, width, size as u64);
                src.resize(start + width, 17);
                src[start + 1..start + 9].copy_from_slice(&(size as u64).to_le_bytes());
                src.extend((0..size).map(|i| if size == 512 { 4 } else { i as u8 }));
            }
            src.push(3);
        }
        layout.record(src.len(), 80, BLOCK as u64);
        src.extend([2; 29]);
        let encoded = layout.candidate(&src, 5, false).unwrap().unwrap();
        assert_eq!(
            crate::dense::restore(&encoded.bytes, src.len()).unwrap(),
            src
        );
    }

    #[test]
    fn legacy_reverse_payloads_keep_direction_delta() {
        let mut fields = vec![0u8; 25 * 8];
        fields[8] = 1;
        // Два первых тела читаются с конца. Третье возвращается к прямому порядку.
        fields[8 * 8] = 128;
        fields[8 * 8 + 2] = 128;
        fields.extend([2, 3, 4, 5, 6, 7, 1, 0]);
        let mut frame = vec![2, 1, 0, 0, 0, 0, 0, 25, 128, 8, 0];
        frame.extend(zyl_codecs::zst::compress(&fields, 5).unwrap());
        let restored = crate::dense::restore(&frame, fields.len()).unwrap();
        for (i, row) in restored.as_chunks::<26>().0.iter().enumerate() {
            assert_eq!(row[25] as usize, i);
            assert_eq!(row[8], 0);
        }
    }
}
