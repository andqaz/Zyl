//! Очередь файловых операций сохраняет порядок дерева. Декодер и диск работают независимо.
use anyhow::Result;
use std::{
    fs::File,
    io::{self, Seek, SeekFrom, Write},
    ops::Range,
    path::{Path, PathBuf},
    sync::{
        Arc,
        mpsc::{SyncSender, sync_channel},
    },
    time::SystemTime,
};
pub(crate) enum Action {
    Open(PathBuf),
    Whole(PathBuf, Arc<Vec<u8>>, Range<usize>, SystemTime),
    #[cfg(windows)]
    Sparse,
    Seek(u64),
    Data(Arc<Vec<u8>>, Range<usize>),
    Finish(Option<u64>, SystemTime),
}
#[cfg(target_os = "linux")]
const GROUP: usize = 128;
#[cfg(windows)]
const GROUP: usize = 4;
pub(crate) struct Output {
    senders: Vec<SyncSender<Action>>,
    next: std::cell::Cell<usize>,
}
impl Output {
    pub(crate) fn discard() -> Self {
        Self {
            senders: vec![],
            next: std::cell::Cell::new(0),
        }
    }
    pub(crate) fn send(&self, action: Action) -> Result<()> {
        if self.active() {
            if matches!(action, Action::Open(_) | Action::Whole(..)) {
                // Соседние мелкие файлы часто попадают в один каталог.
                // Одна очередь на группу сокращает конкуренцию за блокировку каталога.
                #[cfg(any(target_os = "linux", windows))]
                {
                    let n = self.next.get();
                    let next = if matches!(action,Action::Whole(_,_,ref r,_) if r.len()<=65536) {
                        n + 1
                    } else {
                        (n / GROUP + 1) * GROUP
                    };
                    self.next.set(next % (GROUP * self.senders.len()));
                }
                #[cfg(not(any(target_os = "linux", windows)))]
                self.next.set((self.next.get() + 1) % self.senders.len())
            }
            #[cfg(any(target_os = "linux", windows))]
            let worker = self.next.get() / GROUP;
            #[cfg(not(any(target_os = "linux", windows)))]
            let worker = self.next.get();
            // Целые файлы независимы. Если писатель ждёт диск, свободная
            // очередь может принять файл, не нарушая порядок фрагментов Open.
            let mut pending = action;
            if matches!(pending, Action::Whole(..)) {
                for index in worker..worker + self.senders.len() {
                    match self.senders[index % self.senders.len()].try_send(pending) {
                        Ok(()) => return Ok(()),
                        Err(std::sync::mpsc::TrySendError::Full(item)) => pending = item,
                        Err(std::sync::mpsc::TrySendError::Disconnected(_)) => {
                            return Err(io::Error::other("output stopped").into());
                        }
                    }
                }
            }
            self.senders[worker]
                .send(pending)
                .map_err(|_| io::Error::other("output stopped"))?
        }
        Ok(())
    }
    pub(crate) fn active(&self) -> bool {
        !self.senders.is_empty()
    }
}
#[cfg(target_os = "linux")]
#[path = "output_linux.rs"]
pub(crate) mod platform;
#[cfg(windows)]
#[path = "output_windows.rs"]
pub(crate) mod platform;

fn consume(rx: std::sync::mpsc::Receiver<Action>) -> io::Result<()> {
    #[cfg(any(target_os = "linux", windows))]
    let mut directory = platform::Directory::default();
    let mut current = None;
    for task in rx {
        match task {
            Action::Whole(path, buf, range, time) => {
                #[cfg(target_os = "linux")]
                let mut f = directory.create(&path)?;
                #[cfg(windows)]
                let mut f = directory.create_sized(&path, range.len() as u64)?;
                #[cfg(not(any(target_os = "linux", windows)))]
                let mut f = File::options().write(true).create_new(true).open(path)?;
                f.write_all(&buf[range])?;
                f.set_modified(time)?;
            }
            Action::Open(p) => current = Some(File::create_new(p)?),
            #[cfg(windows)]
            Action::Sparse => crate::sparse::prepare(
                current
                    .as_ref()
                    .ok_or_else(|| io::Error::other("no file"))?,
            )?,
            Action::Seek(at) => {
                current
                    .as_mut()
                    .ok_or_else(|| io::Error::other("no file"))?
                    .seek(SeekFrom::Start(at))?;
            }
            Action::Data(b, r) => current
                .as_mut()
                .ok_or_else(|| io::Error::other("no file"))?
                .write_all(&b[r])?,
            Action::Finish(len, t) => {
                let file = current.take().ok_or_else(|| io::Error::other("no file"))?;
                if let Some(len) = len {
                    file.set_len(len)?
                }
                file.set_modified(t)?;
            }
        }
    }
    Ok(())
}
pub(crate) fn run(root: Option<&Path>, produce: impl FnOnce(Output) -> Result<()>) -> Result<()> {
    if root.is_none() {
        return produce(Output::discard());
    }
    // В двухпроцессорной Linux VM лишние писатели конкурируют с декодером.
    // Очередь сглаживает паузы при создании множества небольших файлов.
    // На APFS восемь писателей перекрывают задержки создания мелких файлов.
    #[cfg(target_os = "macos")]
    let (count, capacity) = (
        std::thread::available_parallelism().map_or(1, |v| v.get().min(8)),
        24,
    );
    #[cfg(not(target_os = "macos"))]
    let (count, capacity) = if cfg!(windows) {
        // На NTFS распаковка соседних записей конкурирует за индекс папки.
        // Группируем мелкие записи и ограничиваем суммарную очередь 96 блоками.
        (
            std::thread::available_parallelism().map_or(1, |n| n.get().min(2)),
            48,
        )
    } else {
        let cpu = std::thread::available_parallelism().map_or(1, usize::from);
        if cfg!(target_os = "linux") && cpu <= 2 {
            (cpu, 128)
        } else {
            ((cpu * 2).min(4), 16)
        }
    };
    std::thread::scope(|scope| {
        let mut queue = Output::discard();
        let mut workers = vec![];
        for _ in 0..count {
            let (tx, rx) = sync_channel(capacity);
            queue.senders.push(tx);
            workers.push(scope.spawn(move || consume(rx)));
        }
        let result = produce(queue);
        for worker in workers {
            worker
                .join()
                .map_err(|_| io::Error::other("output worker failed"))??
        }
        result
    })
}
