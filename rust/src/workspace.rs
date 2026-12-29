//! Защита временного каталога командной строки от жёсткого завершения процесса.
//! Помощник создаёт каталог сам либо принимает его идентификатор для 7z в Windows.
//! Он не принимает команд на удаление произвольного пути и не сканирует соседей.
use anyhow::{Context, Result, ensure};
use std::{
    io::{self, BufRead, Read, Write},
    path::{Path, PathBuf},
    process::{Child, Command, Stdio},
    sync::OnceLock,
};
mod deferred;
pub(crate) mod pending;
#[cfg(unix)]
pub(crate) mod single;
#[cfg(windows)]
#[path = "workspace_windows.rs"]
pub(crate) mod windows;
const FLAG: &str = "--own-temporary-directory";
static PROGRAM: OnceLock<PathBuf> = OnceLock::new();
/// Инициализирует режим CLI. Возвращает true, если выполнен только протокол рабочего каталога.
pub fn initialize() -> Result<bool> {
    let mut args = std::env::args_os().skip(1);
    let flag = args.next();
    #[cfg(windows)]
    if flag.as_deref() == Some(std::ffi::OsStr::new(windows::FLAG)) {
        let parent = args.next().context("missing workspace parent")?;
        ensure!(args.next().is_none());
        windows::guard(Path::new(&parent))?;
        return Ok(true);
    }
    if !flag.is_some_and(|flag| flag == FLAG) {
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
    #[cfg(windows)]
    let key = windows::identify(owned.path())?.1;
    #[cfg(unix)]
    let anchor = std::fs::File::open(owned.path())?;
    writeln!(io::stdout(), "{name}")?;
    io::stdout().flush()?;
    // После передачи имени TempDir не должен удалять дерево по одному пути,
    // в том числе при ошибке канала или смене накопителя.
    let path = owned.keep();
    let mut one = [0; 1];
    ensure!(io::stdin().read(&mut one)? == 0, "unexpected command");
    #[cfg(windows)]
    {
        windows::cleanup(&path, &key, false)?;
    }
    #[cfg(unix)]
    {
        use std::os::unix::fs::MetadataExt;
        let original = anchor.metadata()?;
        let current = path.symlink_metadata()?;
        ensure!(
            current.is_dir() && current.dev() == original.dev() && current.ino() == original.ino(),
            "workspace identity changed"
        );
        std::fs::remove_dir_all(&path)?;
    }
    Ok(true)
}
/// После TerminateProcess канал может закрыться раньше файловых дескрипторов.
/// Повторяем только временные ошибки Windows в собственном каталоге помощника.
#[cfg(windows)]
fn retry_cleanup(mut remove: impl FnMut() -> io::Result<()>) -> io::Result<()> {
    use std::{thread, time::Duration};
    const ACCESS_DENIED: i32 = 5;
    const SHARING_VIOLATION: i32 = 32;
    const DIR_NOT_EMPTY: i32 = 145;
    for delay in [10, 20, 40, 80, 160, 320, 640, 1000] {
        match remove() {
            Ok(()) => return Ok(()),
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
    remove()
}

pub(crate) struct Workspace {
    path: PathBuf,
    child: Option<Child>,
    ticket: OnceLock<deferred::Ticket>,
}
impl Workspace {
    pub(crate) fn start(parent: &Path) -> Result<Self> {
        let Some(exe) = PROGRAM.get() else {
            return Ok(Self {
                path: parent.to_owned(),
                child: None,
                ticket: OnceLock::new(),
            });
        };
        deferred::sweep(parent);
        let mut command = Command::new(exe);
        #[cfg(windows)]
        {
            use std::os::windows::process::CommandExt;
            // Помощнику нужны только каналы. Скрытая консоль запускает ещё и conhost.
            command.creation_flags(windows_sys::Win32::System::Threading::DETACHED_PROCESS);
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
            ticket: OnceLock::new(),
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
    /// Регистрирует только создаваемый файл архива. Содержимое каталогов
    /// распаковки и журналы возобновления не подлежат отложенному удалению.
    pub(crate) fn temporary(&self, suffix: &str) -> io::Result<tempfile::NamedTempFile> {
        let file = tempfile::Builder::new()
            .rand_bytes(20)
            .suffix(suffix)
            .tempfile_in(&self.path)?;
        if self.child.is_some() {
            match deferred::Ticket::record(&self.path, &file) {
                Ok(ticket) => {
                    if let Err(extra) = self.ticket.set(ticket) {
                        extra.finish();
                        return Err(io::Error::other("duplicate workspace file"));
                    }
                }
                Err(error) => eprintln!("workspace registration: {error}"),
            }
        }
        Ok(file)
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
                Ok(status) if status.success() => {
                    if let Some(ticket) = self.ticket.take() {
                        ticket.finish();
                    }
                }
                Ok(status) => eprintln!("workspace cleanup failed: {status}"),
                Err(e) => eprintln!("workspace wait failed: {e}"),
            }
        }
    }
}
