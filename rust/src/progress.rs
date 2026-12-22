//! Ограниченный по частоте вывод прогресса для клиентов командной строки.
use std::{
    io::{self, Write},
    sync::{Mutex, OnceLock},
    time::{Duration, Instant},
};
/// Передаёт счётчик только клиентам, читающим протокол прогресса.
pub(crate) fn skipped_links(count: usize) {
    if REPORT.get().is_some() || crate::control::listening() {
        let _ = writeln!(io::stdout(), "ZYL_SKIPPED_LINKS {count}");
    }
}

/// Сообщает о замене или пропуске ссылки при извлечении на FAT.
pub(crate) fn link_notice(action: &str, name: &str) {
    if REPORT.get().is_some() || crate::control::listening() {
        let _ = writeln!(
            io::stdout(),
            "ZYL_FAT {} {name}",
            if action == "COPY" { "+" } else { "-" }
        );
    } else {
        eprintln!("warning: FAT {action} {name}");
    }
}

static REPORT: OnceLock<Mutex<Report>> = OnceLock::new();
struct Report {
    names: bool,
    percent: bool,
    last: Option<Instant>,
    total: u64,
    done: u64,
    shown: u8,
}
/// Включает протокол на одну операцию CLI. В библиотечном режиме вывод отключён.
pub fn start(files: bool, progress: bool, total: u64) {
    if files || progress {
        let _ = REPORT.set(Mutex::new(Report {
            names: files,
            percent: progress,
            last: None,
            total,
            done: 0,
            shown: 0,
        }));
        if progress {
            let _ = writeln!(io::stdout(), "PROGRESS 0");
        }
    }
}
pub(crate) fn report(name: &str, n: u64) {
    let Some(lock) = REPORT.get() else { return };
    let Ok(mut state) = lock.lock() else { return };
    if state.names
        && !name.is_empty()
        && state
            .last
            .is_none_or(|t| t.elapsed() >= Duration::from_millis(100))
    {
        let _ = writeln!(
            io::stdout(),
            "CURRENT {}",
            name.replace(char::is_control, " ")
        );
        state.last = Some(Instant::now());
    }
    state.done = state.done.saturating_add(n);
    if state.percent && state.total != 0 {
        let percent = (state.done.saturating_mul(100) / state.total).min(99) as u8;
        if percent > state.shown {
            state.shown = percent;
            let _ = writeln!(io::stdout(), "PROGRESS {percent}");
        }
    }
}
/// Сообщает о завершении только после успешной публикации.
pub fn finish() {
    if let Some(lock) = REPORT.get()
        && lock.lock().is_ok_and(|s| s.percent)
    {
        let _ = writeln!(io::stdout(), "PROGRESS 100");
    }
}
