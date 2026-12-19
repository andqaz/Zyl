//! Защита временного каталога командной строки от жёсткого завершения процесса.
//! Помощник сам создаёт случайный каталог и держит дескриптор до закрытия канала.
//! Он не принимает команд на удаление произвольного пути и не сканирует соседей.
use anyhow::{Context, Result, ensure};
use std::{
    io::{self, BufRead, Read, Write},
    path::{Path, PathBuf},
    process::{Child, Command, Stdio},
    sync::OnceLock,
};
const FLAG: &str = "--own-temporary-directory";
static PROGRAM: OnceLock<PathBuf> = OnceLock::new();
/// Инициализирует режим CLI. Возвращает true, если выполнен только протокол рабочего каталога.
pub fn initialize() -> Result<bool> {
    let mut args = std::env::args_os().skip(1);
    if !args.next().is_some_and(|flag| flag == FLAG) {
        PROGRAM
            .set(std::env::current_exe()?)
            .map_err(|_| anyhow::anyhow!("already initialized"))?;
        return Ok(false);
    }
    let parent = args.next().context("missing workspace parent")?;
    ensure!(args.next().is_none());
    let mut builder = tempfile::Builder::new();
    builder.prefix(".zyl-work-").rand_bytes(20);
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        builder.permissions(std::fs::Permissions::from_mode(0o700));
    }
    let owned = builder.tempdir_in(parent)?;
    let name = owned
        .path()
        .file_name()
        .and_then(|s| s.to_str())
        .context("temporary name")?;
    writeln!(io::stdout(), "{name}")?;
    io::stdout().flush()?;
    let mut one = [0; 1];
    ensure!(io::stdin().read(&mut one)? == 0, "unexpected command");
    #[cfg(windows)]
    cleanup_windows(owned)?;
    #[cfg(not(windows))]
    owned.close()?;
    Ok(true)
}
/// После TerminateProcess канал может закрыться раньше файловых дескрипторов.
/// Повторяем только временные ошибки Windows в собственном каталоге помощника.
#[cfg(windows)]
fn cleanup_windows(owned: tempfile::TempDir) -> io::Result<()> {
    use std::{fs, thread, time::Duration};
    const ACCESS_DENIED: i32 = 5;
    const SHARING_VIOLATION: i32 = 32;
    const DIR_NOT_EMPTY: i32 = 145;
    for delay in [10, 20, 40, 80, 160, 320, 640, 1000] {
        match fs::remove_dir_all(owned.path()) {
            Ok(()) => {
                // Не удалять повторно по имени, которое уже могло освободиться.
                let _ = owned.keep();
                return Ok(());
            }
            Err(e)
                if matches!(
                    e.raw_os_error(),
                    Some(ACCESS_DENIED | SHARING_VIOLATION | DIR_NOT_EMPTY)
                ) =>
            {
                thread::sleep(Duration::from_millis(delay));
            }
            Err(e) => return Err(e),
        }
    }
    owned.close()
}

pub(crate) struct Workspace {
    path: PathBuf,
    child: Option<Child>,
}
impl Workspace {
    pub(crate) fn start(parent: &Path) -> Result<Self> {
        let Some(exe) = PROGRAM.get() else {
            return Ok(Self {
                path: parent.to_owned(),
                child: None,
            });
        };
        let mut command = Command::new(exe);
        #[cfg(windows)]
        {
            use std::os::windows::process::CommandExt;
            command.creation_flags(windows_sys::Win32::System::Threading::CREATE_NO_WINDOW);
        }
        let child = command
            .arg(FLAG)
            .arg(parent)
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .spawn()?;
        let mut owner = Self {
            path: parent.to_owned(),
            child: Some(child),
        };
        let pipe = owner
            .child
            .as_mut()
            .and_then(|c| c.stdout.take())
            .context("workspace pipe")?;
        let mut name = String::new();
        io::BufReader::new(pipe).take(128).read_line(&mut name)?;
        let name = name.trim_end();
        ensure!(
            name.starts_with(".zyl-work-")
                && name.len() == 30
                && name[10..].bytes().all(|b| b.is_ascii_alphanumeric()),
            "invalid workspace handshake"
        );
        owner.path.push(name);
        ensure!(owner.path.symlink_metadata()?.is_dir());
        Ok(owner)
    }
    pub(crate) fn path(&self) -> &Path {
        &self.path
    }
}
impl Drop for Workspace {
    fn drop(&mut self) {
        if let Some(mut child) = self.child.take() {
            drop(child.stdin.take());
            match child.wait() {
                Ok(status) if status.success() => {}
                Ok(status) => eprintln!("workspace cleanup failed: {status}"),
                Err(e) => eprintln!("workspace wait failed: {e}"),
            }
        }
    }
}
