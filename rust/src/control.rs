//! Приостановка и отмена из закрываемого канала AppKit и GTK.
//! Библиотечные вызовы вне desktop-job не запускают фоновый поток.
use std::{
    io::{self, BufRead},
    sync::{
        Condvar, Mutex,
        atomic::{AtomicU8, Ordering},
    },
};
const RUN: u8 = 0;
const PAUSE: u8 = 1;
const STOP: u8 = 2;
#[cfg(unix)]
static ANSWERS: Mutex<Option<std::sync::mpsc::Receiver<String>>> = Mutex::new(None);
#[cfg(unix)]
pub(crate) fn conflict(path: &std::path::Path) -> anyhow::Result<String> {
    prompt(&format!(
        "CONFLICT {}",
        path.display().to_string().replace(char::is_control, " ")
    ))
}

#[cfg(unix)]
fn prompt(message: &str) -> anyhow::Result<String> {
    use std::io::Write;
    let guard = ANSWERS.lock().unwrap_or_else(|e| e.into_inner());
    let Some(rx) = guard.as_ref() else {
        anyhow::bail!("no owner")
    };
    println!("{message}");
    io::stdout().flush()?;
    loop {
        checkpoint()?;
        match rx.recv_timeout(std::time::Duration::from_millis(100)) {
            Ok(choice) => return Ok(choice),
            Err(std::sync::mpsc::RecvTimeoutError::Disconnected) => anyhow::bail!("owner closed"),
            Err(std::sync::mpsc::RecvTimeoutError::Timeout) => continue,
        }
    }
}
#[cfg(unix)]
pub(crate) fn confirm_links(count: usize) -> anyhow::Result<()> {
    anyhow::ensure!(
        prompt(&format!("ZYL_LINKS {count}"))? == "ConflictSkip",
        "cancelled"
    );
    Ok(())
}

static LISTENING: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false);

pub(crate) fn listening() -> bool {
    LISTENING.load(Ordering::Relaxed)
}

static STATE: AtomicU8 = AtomicU8::new(RUN);
static LOCK: Mutex<()> = Mutex::new(());
static WAKE: Condvar = Condvar::new();
fn set(value: u8) {
    let _lock = LOCK.lock().unwrap_or_else(|e| e.into_inner());
    STATE.store(value, Ordering::Release);
    WAKE.notify_all();
}
/// После чтения пароля слушает команды до закрытия канала владельцем.
pub fn listen() {
    LISTENING.store(true, Ordering::Relaxed);
    zyl_codecs::set_checkpoint(checkpoint);
    #[cfg(unix)]
    let (tx, rx) = std::sync::mpsc::sync_channel(1);
    #[cfg(unix)]
    {
        *ANSWERS.lock().unwrap_or_else(|e| e.into_inner()) = Some(rx);
    }
    std::thread::spawn(move || {
        for line in io::stdin().lock().lines() {
            match line.as_deref() {
                Ok("PAUSE") => {
                    set(PAUSE);
                    println!("ZYL_STATE PAUSE")
                }
                Ok("RESUME") => {
                    set(RUN);
                    println!("ZYL_STATE RESUME")
                }
                Ok("CANCEL") | Err(_) => break,
                #[cfg(unix)]
                Ok(answer) if answer.starts_with("Conflict") => {
                    if tx.try_send(answer.to_owned()).is_err() {
                        break;
                    }
                }
                _ => {}
            }
        }
        set(STOP)
    });
}
pub(crate) fn checkpoint() -> io::Result<()> {
    if STATE.load(Ordering::Acquire) == RUN {
        return Ok(());
    }
    let lock = LOCK.lock().unwrap_or_else(|e| e.into_inner());
    let _guard = WAKE
        .wait_while(lock, |_| STATE.load(Ordering::Acquire) == PAUSE)
        .unwrap_or_else(|e| e.into_inner());
    if STATE.load(Ordering::Acquire) == STOP {
        return Err(io::Error::other("cancelled"));
    }
    Ok(())
}
