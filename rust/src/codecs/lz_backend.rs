//! Выбор потокового кодера LZMA для 7z, XZ и одиночных файлов.
//! Параметры словаря задаёт контейнер. Потоки адресов BCJ2 сохраняют
//! специализированную модель Zyl независимо от настройки ускорителя.
use super::{backends, lzma};
use lzma_rust2::{Lzma2Options, Lzma2Writer, LzmaOptions, LzmaWriter};
use std::io::{self, Write};

/// Кодер с единственным владельцем выхода и явным завершением потока.
pub struct Writer<W: Write>(Engine<W>);

enum Engine<W: Write> {
    Pending {
        out: Option<W>,
        level: u32,
        dict: u32,
        alone: Option<bool>,
    },
    Sdk(super::sdk_writer::Writer<W>),
    Own(Box<lzma::Writer<W>>),
    First(Box<LzmaWriter<io::BufWriter<W>>>),
    Second(Box<Lzma2Writer<W>>),
}

// На плотных уровнях пробуем не более 16 КиБ теми же моделями и
// словарём, что и для потока. Небольшой выигрыш не окупает дорогой поиск.
enum Choice {
    Own,
    Alt,
    Sdk,
}
fn prefer_dense(data: &[u8], level: u32, dict: u32, allow_sdk: bool) -> io::Result<Choice> {
    if data.len() < 4096 {
        return Ok(Choice::Own);
    }
    let sample = &data[..data.len().min(16 << 10)];
    let mut baseline = lzma::Writer::second(Vec::new(), level, dict);
    baseline.write_all(sample)?;
    let bytes = baseline.finish()?.len();
    let mut options = Lzma2Options::with_preset(level.min(9));
    options.lzma_options.dict_size = dict.min(lzma::DICT as u32);
    let mut trial = Lzma2Writer::new(Vec::new(), options);
    trial.write_all(sample)?;
    let alt = trial.finish()?.len();
    let sdk = if allow_sdk {
        super::sdk::encode(sample, level, dict.min(lzma::DICT as u32), true)?.len()
    } else {
        usize::MAX
    };
    Ok(if alt.min(sdk) * 100 >= bytes * 97 {
        Choice::Own
    } else if sdk <= alt {
        Choice::Sdk
    } else {
        Choice::Alt
    })
}

impl<W: Write> Writer<W> {
    /// Создаёт LZMA2 для Solid-блока с заданным словарём и уровнем сжатия.
    pub fn solid(dest: W, level: u32, dict: u32) -> Self {
        // Для многозаписного блока SDK использует быстрый поиск на 5–7,
        // оптимальный разбор на 8–9. Явный выбор кодека имеет приоритет.
        if level >= 5 && dict >= 4096 && backends::sdk(true) {
            return Self(Engine::Sdk(super::sdk_writer::Writer::solid(
                dest, level, dict,
            )));
        }
        Self::second(dest, level, dict)
    }

    /// Создаёт LZMA2 с окном не больше объявленного в заголовке.
    pub fn second(dest: W, level: u32, dict: u32) -> Self {
        if dict >= 4096 && backends::sdk(false) {
            return Self(Engine::Sdk(super::sdk_writer::Writer::new(
                dest, level, dict, true,
            )));
        }
        if level >= 8 && dict >= 4096 && backends::forced().is_none() {
            return Self(Engine::Pending {
                out: Some(dest),
                level,
                dict,
                alone: None,
            });
        }
        Self::second_selected(dest, level, dict, backends::alternate(false))
    }
    fn second_selected(dest: W, level: u32, dict: u32, alternate: bool) -> Self {
        if !alternate || dict < 4096 {
            return Self(Engine::Own(Box::new(lzma::Writer::second(
                dest, level, dict,
            ))));
        }
        let mut opts = Lzma2Options::with_preset(level.min(9));
        opts.lzma_options.dict_size = dict.min(lzma::DICT as u32);
        Self(Engine::Second(Box::new(Lzma2Writer::new(dest, opts))))
    }

    /// Подготавливает специализированный кодер четырёхбайтных адресов BCJ2.
    pub fn addresses(dest: W, level: u32) -> Self {
        Self(Engine::Own(Box::new(lzma::Writer::addresses(dest, level))))
    }

    /// Создаёт LZMA с заголовком Alone или без него. Возвращает ошибку записи заголовка.
    pub fn first(dest: W, level: u32, alone: bool, dict: u32) -> io::Result<Self> {
        if alone && dict >= 4096 && backends::sdk(level < 8) {
            return Ok(Self(Engine::Sdk(super::sdk_writer::Writer::new(
                dest, level, dict, false,
            ))));
        }
        if level >= 8 && dict >= 4096 && backends::forced().is_none() {
            return Ok(Self(Engine::Pending {
                out: Some(dest),
                level,
                dict,
                alone: Some(alone),
            }));
        }
        Self::first_selected(dest, level, alone, dict, backends::alternate(false))
    }
    fn first_selected(
        dest: W,
        level: u32,
        alone: bool,
        dict: u32,
        alternate: bool,
    ) -> io::Result<Self> {
        if !alternate || dict < 4096 {
            return Ok(Self(Engine::Own(Box::new(lzma::Writer::first(
                dest, level, alone, dict,
            )?))));
        }
        let mut opts = LzmaOptions::with_preset(level.min(9));
        opts.dict_size = dict.min(lzma::DICT as u32);
        // Арифметический кодер может выдавать байты по одному.
        let dest = io::BufWriter::with_capacity(64 << 10, dest);
        let stream = if alone {
            LzmaWriter::new_use_header(dest, &opts, None)?
        } else {
            LzmaWriter::new_no_header(dest, &opts, false)?
        };
        Ok(Self(Engine::First(Box::new(stream))))
    }

    fn select(&mut self, data: &[u8]) -> io::Result<()> {
        if let Engine::Pending {
            out,
            level,
            dict,
            alone,
        } = &mut self.0
        {
            let choice = prefer_dense(data, *level, *dict, *alone != Some(false))?;
            let dest = out.take().ok_or(io::ErrorKind::BrokenPipe)?;
            if matches!(choice, Choice::Sdk) {
                *self = Self(Engine::Sdk(super::sdk_writer::Writer::new(
                    dest,
                    *level,
                    *dict,
                    alone.is_none(),
                )));
                return Ok(());
            }
            let choice = matches!(choice, Choice::Alt);
            *self = match *alone {
                Some(header) => Self::first_selected(dest, *level, header, *dict, choice)?,
                None => Self::second_selected(dest, *level, *dict, choice),
            };
        }
        Ok(())
    }

    /// Даёт XZ доступ к выходу до записи первого блока.
    pub(crate) fn destination(&mut self) -> &mut W {
        match &mut self.0 {
            Engine::Pending { out, .. } => {
                out.as_mut().expect("XZ header precedes encoder selection")
            }
            Engine::Sdk(w) => w.destination(),
            Engine::Own(w) => w.destination(),
            Engine::First(w) => w.inner_mut().get_mut(),
            Engine::Second(w) => w.inner_mut(),
        }
    }

    /// Завершает LZMA2 и сообщает требуемый словарь для заголовка 7z.
    /// Для кодеров с фиксированным окном сохраняет выбор контейнера.
    pub fn finish_with_window(self, window: u32) -> io::Result<(W, u32)> {
        if let Engine::Sdk(w) = self.0 {
            super::checkpoint()?;
            return w.finish_with_window();
        }
        Ok((self.finish()?, window))
    }

    /// Дописывает завершающий маркер и передаёт выход контейнеру.
    pub fn finish(mut self) -> io::Result<W> {
        super::checkpoint()?;
        self.select(&[])?;
        match self.0 {
            Engine::Pending { .. } => Err(io::ErrorKind::BrokenPipe.into()),
            Engine::Sdk(w) => w.finish(),
            Engine::Own(w) => w.finish(),
            Engine::First(w) => w.finish()?.into_inner().map_err(|e| e.into_error()),
            Engine::Second(w) => w.finish(),
        }
    }
}
impl<W: Write> Write for Writer<W> {
    fn write(&mut self, data: &[u8]) -> io::Result<usize> {
        super::checkpoint()?;
        if data.is_empty() {
            return Ok(0);
        }
        self.select(data)?;
        let data = &data[..data.len().min(128 << 10)];
        match &mut self.0 {
            Engine::Pending { .. } => Err(io::ErrorKind::BrokenPipe.into()),
            Engine::Sdk(w) => w.write(data),
            Engine::Own(w) => w.write(data),
            Engine::First(w) => w.write(data),
            Engine::Second(w) => w.write(data),
        }
    }
    fn flush(&mut self) -> io::Result<()> {
        match &mut self.0 {
            Engine::Pending { out, .. } => out.as_mut().ok_or(io::ErrorKind::BrokenPipe)?.flush(),
            Engine::Sdk(w) => w.flush(),
            Engine::Own(w) => w.flush(),
            Engine::First(w) => w.flush(),
            Engine::Second(w) => w.flush(),
        }
    }
}
