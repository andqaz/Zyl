//! Выбор размера очередей ZIP для текущей операции. Учитывает доступные
//! процессоры и ограничение Rayon. На больших деревьях сравнивает пропускную
//! способность двух глубин очереди по уже извлечённым файлам.
use std::time::Instant;

/// Максимум одновременных задач с учётом маски ОС и настроек пула.
pub(crate) fn workers() -> usize {
    #[cfg(windows)]
    let available = crate::classic_output::available_cpus();
    #[cfg(not(windows))]
    let available = std::thread::available_parallelism().map_or(1, usize::from);
    available.min(rayon::current_num_threads()).max(1)
}

/// Возвращает число файлов в порции и предел ожидающих порций.
/// Уменьшаем порцию с ростом параллелизма, сохраняя общий предел записей.
pub(crate) fn pack_limits(workers: usize) -> (usize, usize) {
    // Крупный пул получает больше независимых порций. Для файлов одной
    // порции работник сохраняет свой буфер ввода.
    let items = (64usize.div_ceil(workers.max(1))).clamp(16, 32);
    let entries = if workers <= 2 { 1408 } else { 896 };
    (items, entries / items)
}

#[derive(Clone, Copy)]
struct Sample {
    nanos_per_file: f64,
    bytes_per_file: u64,
}

/// Регулятор числа одновременно запущенных и ожидающих групп извлечения.
/// Для смешанных архивов не сравниваем несопоставимые крупные файлы.
pub(super) struct Window {
    pub(super) limit: usize,
    #[cfg(windows)]
    pub(super) wide: bool,
    alternative: Option<usize>,
    baseline: Option<Sample>,
    started: Option<Instant>,
    count: usize,
    bytes: u64,
    skip: usize,
}

impl Window {
    /// Для однородной серии задаёт измеренную глубину без второй фазы подбора.
    #[cfg(any(windows, target_os = "linux"))]
    pub(super) fn fixed_depth(&mut self, limit: usize) {
        self.limit = limit;
        self.alternative = None;
    }

    /// Независимые каталоги меньше конкурируют за один индекс NTFS.
    #[cfg(windows)]
    pub(super) fn spread_directories(&mut self) {
        if workers() >= 16 {
            self.fixed_depth(16);
            self.wide = true;
        }
    }

    /// На коротких очередях размер остаётся постоянным.
    pub(super) fn new(workers: usize, small_tree: bool) -> Self {
        let ceiling = if small_tree {
            workers
                .saturating_mul(2)
                .clamp(2, if cfg!(windows) { 8 } else { 16 })
        } else if workers >= 3 {
            // Опережающее чтение перекрывает распаковку длинных файлов.
            // Объём буферов дополнительно ограничен в zip_decode.
            256
        } else {
            4
        };
        let limit = if small_tree {
            // На NTFS больше одновременных созданий в одной папке усиливает
            // конкуренцию. Расширяем очередь только по результату пробы.
            workers.clamp(2, if cfg!(windows) { 4 } else { 8 })
        } else {
            ceiling
        };
        Self {
            limit,
            #[cfg(windows)]
            wide: false,
            alternative: (ceiling > limit).then_some(ceiling),
            baseline: None,
            started: None,
            count: 0,
            bytes: 0,
            skip: 0,
        }
    }

    /// Учитывает только успешно записанные группы. Пропускает остаток
    /// предыдущей очереди, чтобы он не завышал скорость второго замера.
    pub(super) fn completed(&mut self, files: usize, bytes: u64, outstanding: usize) {
        if self.alternative.is_none() {
            return;
        }
        if self.skip > 0 {
            self.skip -= 1;
            return;
        }
        let Some(started) = self.started else {
            self.started = Some(Instant::now());
            return;
        };
        self.count += files;
        self.bytes += bytes;
        if self.count < 384 {
            return;
        }
        let sample = Sample {
            nanos_per_file: started.elapsed().as_nanos() as f64 / self.count as f64,
            bytes_per_file: self.bytes / self.count as u64,
        };
        self.observe(sample, outstanding);
    }
    fn observe(&mut self, sample: Sample, outstanding: usize) {
        let Some(other) = self.alternative.take() else {
            return;
        };
        if let Some(first) = self.baseline.take() {
            // При разном составе папок или выигрыше меньше 5% экономим память.
            let smaller = first.bytes_per_file.min(sample.bytes_per_file);
            let larger = first.bytes_per_file.max(sample.bytes_per_file);
            if larger > smaller + smaller / 2 + 1024
                || sample.nanos_per_file >= first.nanos_per_file * 0.95
            {
                self.limit = other;
            }
        } else {
            self.baseline = Some(sample);
            self.alternative = Some(std::mem::replace(&mut self.limit, other));
            self.skip = outstanding;
            self.started = None;
            self.count = 0;
            self.bytes = 0;
        }
    }
}

/// Временный приоритет записи. Маркер запрещает перенос на другой поток Rayon.
#[cfg(windows)]
pub(super) struct WritePriority(bool, std::marker::PhantomData<*mut ()>);

#[cfg(windows)]
impl WritePriority {
    /// Учитывает явно заданный пользователем приоритет и отказ Windows.
    pub(super) fn enter() -> Self {
        use windows_sys::Win32::System::Threading::*;
        let changed = unsafe {
            let thread = GetCurrentThread();
            GetThreadPriority(thread) == THREAD_PRIORITY_NORMAL
                && SetThreadPriority(thread, THREAD_PRIORITY_ABOVE_NORMAL) != 0
        };
        Self(changed, std::marker::PhantomData)
    }
}

#[cfg(windows)]
impl Drop for WritePriority {
    fn drop(&mut self) {
        use windows_sys::Win32::System::Threading::*;
        if self.0 {
            unsafe {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    #[cfg(windows)]
    fn priority_is_local_to_wide_writes() {
        use windows_sys::Win32::System::Threading::{GetCurrentThread, GetThreadPriority};
        let current = || unsafe { GetThreadPriority(GetCurrentThread()) };
        let initial = current();
        drop(WritePriority::enter());
        assert_eq!(current(), initial);
    }
    #[test]
    fn pack_queue_is_bounded() {
        for n in 1..=128 {
            let (items, groups) = pack_limits(n);
            assert!((12..=32).contains(&items));
            assert!(items * groups <= if n <= 2 { 1408 } else { 896 });
        }
    }
    #[cfg(windows)]
    #[test]
    fn queue_keeps_only_measurable_gains() {
        for n in [2, 3, 4, 6, 8, 12, 16, 24, 64] {
            for (time, bytes, keep) in [
                (90., 5000, true),
                (98., 5000, false),
                (130., 5000, false),
                (70., 50000, false),
            ] {
                let mut w = Window::new(n, true);
                let start = w.limit;
                w.observe(
                    Sample {
                        nanos_per_file: 100.,
                        bytes_per_file: 5000,
                    },
                    3,
                );
                let trial = w.limit;
                assert!(trial > start && trial <= 16);
                w.observe(
                    Sample {
                        nanos_per_file: time,
                        bytes_per_file: bytes,
                    },
                    0,
                );
                assert_eq!(w.limit, if keep { trial } else { start });
                assert!(w.alternative.is_none());
            }
        }
    }
}
