//! Запись LZMA и LZMA2. Сохраняет историю и состояние вероятностей при
//! выдаче готовых байтов в контейнер. Окно ввода не зависит от длины файла.
use super::{
    matches::{Finder, common},
    model::Model,
    range::Encoder,
};
use anyhow::{Result, ensure};
use std::io::{self, Write};
const PROPS: u8 = 93;
// Для кода x86 дополнительный бит контекста разделяет опкоды и операнды.
const X86_PROPS: u8 = 94;
pub(super) const DICT: usize = 1 << 20;
const MAX_MATCH: usize = 273;
const CHUNK: usize = 2 << 20;

fn encode_symbol(
    data: &[u8],
    pos: usize,
    max: usize,
    find: &mut Finder,
    model: &mut Model,
    r: &mut Encoder,
) -> Result<usize> {
    let normal = find.find(data, pos, max);
    let mut repeat = (0, 0);
    for &back in &model.reps {
        if back > pos {
            continue;
        }
        // Словарь уже измерил эту дистанцию до конца совпадения.
        // Остальные варианты отбрасываем при первом отличии, не вызывая
        // векторный поиск для заведомо проигрывающей ссылки.
        let len = if back == normal.1 {
            normal.0
        } else if data[pos] != data[pos - back]
            || data[pos + repeat.0] != data[pos - back + repeat.0]
        {
            continue;
        } else {
            common(data, pos, pos - back, max)
        };
        if len > repeat.0 {
            repeat = (len, back);
            if len == max {
                break;
            }
        }
    }
    let (mut n, mut d) = model.choose(data, pos, normal, repeat);
    if n == 0 && model.reps[0] <= pos && data[pos] == data[pos - model.reps[0]] && max > 1 {
        d = model.reps[0];
        n = 1;
    }
    model.symbol(r, &data[..pos], n, d, data[pos])?;
    if n >= 65 {
        find.insert_match(data, pos + 1, pos + n);
    } else {
        for i in pos + 1..pos + n {
            find.put(data, i);
        }
    }
    Ok(n.max(1))
}

fn section(
    data: &[u8],
    mut pos: usize,
    find: &mut Finder,
    model: &mut Model,
    mut reset: bool,
    result: &mut Vec<u8>,
) -> Result<(usize, bool)> {
    let (until, store) = super::matches::span(data, pos, CHUNK, find);
    if store {
        let end = until.min(pos + 65536);
        result.push(if pos == 0 { 1 } else { 2 });
        result.extend(((end - pos - 1) as u16).to_be_bytes());
        result.extend_from_slice(&data[pos..end]);
        for i in pos..end {
            find.put(data, i);
        }
        pos = end;
        return Ok((pos, reset));
    }
    let start = pos;
    let mut r = Encoder::new();
    if reset {
        *model = Model::new(model.props, true)?
    }
    while pos < until && r.size() < 65500 && pos - start < CHUNK {
        let max = MAX_MATCH.min(until - pos).min(CHUNK - (pos - start));
        pos += encode_symbol(data, pos, max, find, model, &mut r)?;
    }
    let n = pos - start;
    let packed = r.finish();
    if packed.len() + 6 >= n + 3 && n <= 65536 {
        result.push(if start == 0 { 1 } else { 2 });
        result.extend(((n - 1) as u16).to_be_bytes());
        result.extend_from_slice(&data[start..pos]);
        reset = true;
    } else {
        ensure!(packed.len() <= 65536);
        let control = if start == 0 {
            0xe0
        } else if reset {
            0xc0
        } else {
            0x80
        };
        result.push(control | ((n - 1) >> 16) as u8);
        result.extend(((n - 1) as u16).to_be_bytes());
        result.extend(((packed.len() - 1) as u16).to_be_bytes());
        if reset {
            result.push(model.props)
        }
        result.extend(packed);
        reset = false;
    }

    Ok((pos, reset))
}
/// Запись raw LZMA для 7z, LZMA-Alone или LZMA2.
pub struct Writer<W> {
    dest: W,
    input: Vec<u8>,
    pos: usize,
    level: u32,
    window: usize,
    model: Model,
    range: Option<Encoder>,
    find: Option<Finder>,
    reset: bool,
    eos: bool,
    packet: Vec<u8>,
}
impl<W: Write> Writer<W> {
    #[cfg(not(feature = "alternate-codecs"))]
    /// Создаёт LZMA2 для Solid-блока с заданным словарём и уровнем сжатия.
    pub fn solid(dest: W, level: u32, dict: u32) -> Self {
        Self::second(dest, level, dict)
    }

    #[cfg(not(feature = "alternate-codecs"))]
    /// Завершает поток для 7z с фиксированным словарём контейнера.
    pub fn finish_with_window(self, window: u32) -> io::Result<(W, u32)> {
        Ok((self.finish()?, window))
    }

    /// Поток LZMA2 с ограничением словаря, объявленным контейнером.
    pub fn second(dest: W, level: u32, dict: u32) -> Self {
        Self {
            dest,
            input: Vec::new(),
            pos: 0,
            level: level.min(9),
            window: (dict as usize).clamp(4096, DICT).next_power_of_two(),
            model: Model::new(PROPS, true).unwrap(),
            range: None,
            find: None,
            reset: true,
            eos: false,
            packet: Vec::new(),
        }
    }
    /// LZMA2 для четырёхбайтных адресов BCJ2. Контекст литерала
    /// определяется позицией в адресе, а не предыдущим байтом.
    pub fn addresses(dest: W, level: u32) -> Self {
        const ADDRESS_PROPS: u8 = (2 * 5 + 2) * 9;
        let mut writer = Self::second(dest, level, DICT as u32);
        writer.model = Model::new(ADDRESS_PROPS, true).expect("valid BCJ2 properties");
        writer
    }
    /// LZMA с маркером EOS для Alone, без маркера для 7z.
    pub fn first(dest: W, level: u32, alone: bool, dict: u32) -> io::Result<Self> {
        let mut w = Self::second(dest, level, dict);
        w.range = Some(Encoder::new());
        w.eos = alone;
        Ok(w)
    }
    pub(crate) fn destination(&mut self) -> &mut W {
        &mut self.dest
    }
    fn process(&mut self, last: bool) -> Result<()> {
        let data = &self.input;
        if self.eos && self.find.is_none() {
            let props = if super::branch::Arch::detect(data) == Some(super::branch::Arch::X86) {
                self.model = Model::new(X86_PROPS, false)?;
                X86_PROPS
            } else {
                PROPS
            };
            self.dest.write_all(&[props])?;
            self.dest.write_all(&(DICT as u32).to_le_bytes())?;
            self.dest.write_all(&u64::MAX.to_le_bytes())?;
        }
        let find = self
            .find
            .get_or_insert_with(|| Finder::new(data.len(), self.window, self.level));
        while self.pos < data.len() && (last || self.pos < 2 * DICT) {
            if let Some(r) = &mut self.range {
                if r.size() >= 65536 {
                    r.drain(&mut self.dest)?;
                }
                self.pos += encode_symbol(
                    data,
                    self.pos,
                    MAX_MATCH.min(data.len() - self.pos),
                    find,
                    &mut self.model,
                    r,
                )?;
            } else {
                self.packet.clear();
                (self.pos, self.reset) = section(
                    data,
                    self.pos,
                    find,
                    &mut self.model,
                    self.reset,
                    &mut self.packet,
                )?;
                self.dest.write_all(&self.packet)?;
            }
        }
        if !last {
            crate::checkpoint()?;
            let shift = (self.pos / DICT - 1) * DICT;
            self.input.copy_within(shift.., 0);
            self.input.truncate(self.input.len() - shift);
            find.slide(shift);
            self.pos -= shift;
        }
        Ok(())
    }
    /// Сбрасывает остаток диапазона и возвращает исходный объект записи.
    pub fn finish(mut self) -> io::Result<W> {
        self.process(true).map_err(io::Error::other)?;
        if let Some(mut r) = self.range {
            if self.eos {
                self.model
                    .symbol(&mut r, &self.input, 2, 0x1_0000_0000, 0)
                    .map_err(io::Error::other)?;
            }
            self.dest.write_all(&r.finish())?;
        } else {
            self.dest.write_all(&[0])?;
        }
        Ok(self.dest)
    }
}
impl<W: Write> Write for Writer<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        if self.input.len() == 4 * DICT {
            self.process(false).map_err(io::Error::other)?;
        }
        let n = b.len().min(4 * DICT - self.input.len());
        self.input.extend_from_slice(&b[..n]);
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        self.dest.flush()
    }
}
