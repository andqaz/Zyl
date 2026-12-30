//! Запись 7z и TAR с обёртками. Общий получатель проверяет пути, длины и лимиты извлечения.
use crate::member_meta::MemberMeta;
use crate::validate;
use anyhow::{Context, Result, ensure};
use seven::{ArchiveEntry, ArchiveReader, ArchiveWriter, Password};
use std::{
    fs::{self, File},
    io::{self, Read, Write},
    path::Path,
};
use zyl_codecs::branch::Arch;
#[derive(Clone, Copy, PartialEq)]
pub(crate) enum Format {
    Zyl,
    Zip,
    Seven,
    Tar,
    Gzip,
    Bzip,
    Xz,
    Zstd,
    Lz4,
}
pub(crate) fn format(path: &Path) -> Result<Format> {
    let s = path
        .file_name()
        .context("archive name")?
        .to_string_lossy()
        .to_ascii_lowercase();
    for (ext, kind) in [
        (".zyl", Format::Zyl),
        (".zip", Format::Zip),
        (".7z", Format::Seven),
        (".tar", Format::Tar),
        (".tar.gz", Format::Gzip),
        (".tgz", Format::Gzip),
        (".tar.xz", Format::Xz),
        (".txz", Format::Xz),
        (".tar.bz2", Format::Bzip),
        (".tbz2", Format::Bzip),
        (".tar.zst", Format::Zstd),
        (".tar.lz4", Format::Lz4),
    ] {
        if s.ends_with(ext) {
            return Ok(kind);
        }
    }
    anyhow::bail!("unknown archive extension")
}
fn write_input<W: Write>(src: &Path, mut w: W, tar: bool) -> Result<W> {
    if !tar {
        let mut f = File::open(src)?;
        let before = f.metadata()?;
        ensure!(
            before.is_file()
                && io::copy(&mut f, &mut w)? == before.len()
                && f.metadata()?.modified()? == before.modified()?
        );
        return Ok(w);
    }
    let mut links = crate::links::Sources::default();
    crate::pack::walk_container(src, &mut |path, name, m, up| {
        if up {
            return Ok(());
        }
        let meta = MemberMeta::local(m);
        if m.is_dir() {
            return crate::tar_writer::append(&mut w, name, true, 0, meta, &mut io::empty());
        }
        if m.is_symlink() {
            let dest = crate::classic_links::target(path, name)?;
            return crate::tar_writer::append(
                &mut w,
                name,
                false,
                dest.len() as u64,
                meta.symlink(),
                &mut dest.as_bytes(),
            );
        }
        ensure!(m.is_file(), "unsupported TAR input");
        let mut f = File::open(path)?;
        if let (_, Some(dest)) = links.classify(&f, m, name)? {
            return crate::tar_writer::append(
                &mut w,
                name,
                false,
                dest.len() as u64,
                meta.hardlink(),
                &mut dest.as_bytes(),
            );
        }
        crate::tar_writer::append(&mut w, name, false, m.len(), meta, &mut f)?;
        let after = f.metadata()?;
        ensure!(
            after.len() == m.len() && after.modified()? == m.modified()?,
            "TAR input changed"
        );
        Ok(())
    })?;
    crate::tar_writer::finish(&mut w)?;
    Ok(w)
}
pub(crate) fn pack(
    kind: Format,
    src: &Path,
    out: &mut File,
    level: u32,
    password: Option<&[u8]>,
    seven: crate::SevenProfile,
) -> Result<()> {
    match kind {
        Format::Seven => pack_seven(src, out, level, password, seven),
        _ => encode(kind, src, out, level, true),
    }
}
/// Передаёт метаданные и блоки контейнеру с обычным либо отложенным выходом.
pub(crate) fn pack_seven<W: Write + io::Seek>(
    src: &Path,
    out: &mut W,
    level: u32,
    password: Option<&[u8]>,
    seven: crate::SevenProfile,
) -> Result<()> {
    let mut links = crate::classic_links::PackLinks::default();
    let mut a = seven_writer(out, level, password)?;
    let solid = seven.solid;
    if seven.ppmd {
        a.use_ppmd();
    }
    let mut dictionary = None;
    let mut bcj2 = false;
    use crate::seven_input::Source;
    let mut open = 0;
    #[cfg(windows)]
    let mut pool = None;
    let flush = |a: &mut ArchiveWriter<&mut W>,
                 batch: &mut Vec<ArchiveEntry>,
                 readers: &mut Vec<Source>,
                 size,
                 bcj2|
     -> Result<()> {
        let entries = std::mem::take(batch);
        #[cfg(windows)]
        crate::seven_input::prepare(readers, &mut pool)?;
        #[cfg(not(windows))]
        readers.iter_mut().try_for_each(Source::prepare)?;
        let sources = std::mem::take(readers);
        if bcj2 {
            a.push_branches(entries, sources, size)?;
        } else {
            a.push_archive_entries(entries, sources)?;
        }
        Ok(())
    };
    #[cfg(windows)]
    let mut flush = flush;
    let independent = !solid && !seven.ppmd && password.is_none() && (1..=7).contains(&level);
    let mut short = crate::seven_input::Independent::default();
    let mut batch = Vec::new();
    let mut readers = Vec::new();
    let mut size = 0u64;
    crate::pack::walk_container(src, &mut |path, name, m, up| {
        if up {
            return Ok(());
        }
        // Независимые записи могут выбирать фильтр на рабочем потоке.
        // Большие файлы и Solid-блоки сохраняют потоковый путь.
        if independent
            && m.is_file()
            && (1..=crate::seven_input::MAX_INDEPENDENT).contains(&m.len())
        {
            if short.enqueue(path, name, m)? {
                short.flush(&mut a, level)?;
            }
            return Ok(());
        }
        short.flush(&mut a, level)?;
        if m.is_symlink() {
            let Some(dest) = links.resolve(path, name)? else {
                return Ok(());
            };
            let mut entry = ArchiveEntry::new_file(name);
            entry.has_windows_attributes = true;
            entry.windows_attributes = crate::classic_links::ATTRIBUTES;
            a.push_archive_entry(entry, Some(dest.as_bytes()))?;
            return Ok(());
        }
        let entry = ArchiveEntry::from_metadata(m, name.to_owned());
        if m.is_dir() || m.len() == 0 {
            a.push_archive_entry::<File>(entry, None)?;
        } else {
            // На Unix первые файлы читаются напрямую. Остальные мелкие
            // записи не требуют удержания дескриптора до конца блока.
            let mut input =
                if batch.is_empty() || (cfg!(unix) && open < crate::seven_input::OPEN_LIMIT / 2) {
                    Source::File(File::open(path)?)
                } else {
                    Source::pending(path, m)?
                };
            if matches!(input, Source::File(_)) {
                open += 1;
            }
            if batch.is_empty() && level != 0 && !seven.ppmd {
                let filter = match &mut input {
                    Source::File(file) => branch_method(file, m.len())?,
                    _ => anyhow::bail!("7z first input must be open"),
                };
                let limit = if solid {
                    1 << 20
                } else {
                    m.len().clamp(4096, 1 << 20).next_power_of_two() as u32
                };
                // У BCJ2 четыре независимых потока. Не допускаем
                // обхода AES и лишних заголовков на маленьких блоках.
                bcj2 = password.is_none()
                    && level >= 5
                    && m.len() >= 262144
                    && filter == Some(Arch::X86);
                let key = (limit, filter);
                if dictionary != Some(key) {
                    a.configure(limit, filter);
                    dictionary = Some(key);
                }
            }
            batch.push(entry);
            readers.push(input);
            size += m.len();
            if !solid || crate::seven_input::full(batch.len(), open, size) {
                flush(&mut a, &mut batch, &mut readers, size, bcj2)?;
                open = 0;
                size = 0;
            }
        }
        Ok(())
    })?;
    short.flush(&mut a, level)?;
    if !batch.is_empty() {
        flush(&mut a, &mut batch, &mut readers, size, bcj2)?;
    }
    a.finish()?;
    links.report();
    Ok(())
}
fn encode(kind: Format, src: &Path, out: &mut File, level: u32, tar: bool) -> Result<()> {
    encode_stream(kind, out, level, |writer| {
        write_input(src, writer, tar)?;
        Ok(())
    })
}
/// Передаёт поток в выбранный кодек и проверяет запись его завершающих блоков.
pub(crate) fn encode_stream(
    kind: Format,
    out: &mut File,
    level: u32,
    emit: impl FnOnce(&mut dyn Write) -> Result<()>,
) -> Result<()> {
    fn feed<W: Write>(emit: impl FnOnce(&mut dyn Write) -> Result<()>, mut writer: W) -> Result<W> {
        emit(&mut writer)?;
        Ok(writer)
    }
    match kind {
        Format::Tar => {
            emit(out)?;
        }
        Format::Gzip => {
            feed(emit, crate::codecs::gzip::Encoder::new(out, level)?)?.finish()?;
        }
        Format::Bzip => {
            zyl_codecs::backends::write_bzip(out, level, emit)?;
        }
        Format::Xz => {
            feed(emit, crate::codecs::xz::Encoder::new(out, level)?)?.finish()?;
        }
        Format::Zstd => {
            zyl_codecs::backends::write_zstandard(out, level as i32, emit)?;
        }
        Format::Lz4 => {
            feed(emit, zyl_codecs::lz4::FrameEncoder::new(out))?.finish()?;
        }
        _ => anyhow::bail!("invalid container"),
    }
    Ok(())
}
/// Пишет поток порциями, проверяя отмену и точную длину записи.
pub(crate) fn copy_large(
    input: &mut dyn Read,
    writer: &mut dyn Write,
    size: u64,
    buffer: &mut Vec<u8>,
) -> Result<()> {
    // Обычная копия через dyn Read дробит запись на вызовы по 8 КиБ.
    // Переиспользуем один буфер и проверяем EOF даже на границе порции.
    let mut left = size;
    buffer.resize(256 << 10, 0);
    while left != 0 {
        crate::control::checkpoint()?;
        let count = left.min(buffer.len() as u64) as usize;
        input.read_exact(&mut buffer[..count])?;
        writer.write_all(&buffer[..count])?;
        left -= count as u64;
    }
    ensure!(input.read(&mut [0])? == 0, "invalid file length");
    Ok(())
}
fn read_small(input: &mut dyn Read, size: u64, buffer: &mut Vec<u8>) -> Result<()> {
    // Округляем до размерного класса, чтобы случайный рост записи с 120
    // до 121 КиБ не оставлял в очереди буфер ёмкостью 240 КиБ.
    let size = size as usize;
    if buffer.capacity() < size {
        buffer.reserve_exact(size.next_power_of_two() - buffer.len());
    }
    buffer.resize(size, 0);
    input.read_exact(buffer)?;
    ensure!(input.read(&mut [0])? == 0, "invalid file length");
    Ok(())
}
pub(crate) type Receiver<'a> =
    dyn FnMut(&str, bool, u64, MemberMeta, &mut dyn Read) -> Result<()> + 'a;
pub(crate) struct Sink<'a> {
    directories: Vec<(String, MemberMeta)>,
    directory_bytes: usize,
    receiver: Option<&'a mut Receiver<'a>>,
    root: Option<&'a Path>,
    list: bool,
    left: u64,
    queues: Vec<crate::classic_output::Queue>,
    #[cfg(any(windows, target_os = "macos"))]
    compact_seven: bool,
    #[cfg(any(windows, target_os = "linux"))]
    pub(super) directory: crate::output::platform::Directory,
    turn: usize,
    parent: std::path::PathBuf,
    buffer: Vec<u8>,
    hardlinks: Vec<(String, String)>,
    links: crate::classic_links::Deferred,
}
impl<'a> Sink<'a> {
    pub(crate) fn new(root: Option<&'a Path>, list: bool) -> Self {
        Self {
            directories: Vec::new(),
            directory_bytes: 0,
            receiver: None,
            root,
            list,
            left: 1 << 44,
            queues: if root.is_some() && cfg!(target_os = "macos") {
                vec![Default::default(), Default::default()]
            } else {
                Vec::new()
            },
            #[cfg(any(windows, target_os = "linux"))]
            directory: Default::default(),
            #[cfg(any(windows, target_os = "macos"))]
            compact_seven: false,
            turn: 0,
            parent: Default::default(),
            buffer: Vec::new(),
            hardlinks: Vec::new(),
            links: Default::default(),
        }
    }
    pub(crate) fn forward(receiver: &'a mut Receiver<'a>) -> Self {
        Self {
            receiver: Some(receiver),
            ..Self::new(None, false)
        }
    }
    pub(crate) fn forwarding(&self) -> bool {
        self.receiver.is_some()
    }
    /// При конвертации передаёт текст цели, не разыменовывая ссылку на диске.
    pub(crate) fn link(
        &mut self,
        name: &str,
        size: u64,
        meta: MemberMeta,
        input: &mut dyn Read,
    ) -> Result<()> {
        ensure!((1..=4096).contains(&size), "invalid link size");
        if !self.forwarding() {
            return self
                .links
                .record(name, size, input, self.root.is_some(), self.root);
        }
        ensure!(self.root.is_none(), "link extraction unsupported");
        let mut dest = String::new();
        input.take(size + 1).read_to_string(&mut dest)?;
        ensure!(
            dest.len() as u64 == size && crate::links::safe(name, &dest),
            "unsafe link"
        );
        self.entry(name, false, size, meta.symlink(), &mut dest.as_bytes())
    }
    /// Возвращает закрытый каталог распаковки для отложенных ссылок RAR.
    pub(crate) fn link_root(&self) -> Result<Option<&Path>> {
        ensure!(
            self.receiver.is_none(),
            "conversion of links is not supported"
        );
        Ok(self.root)
    }
    /// На Linux при MSZIP перекрываем декодирование с записью групп файлов.
    #[cfg(target_os = "linux")]
    pub(crate) fn pipeline(&mut self) {
        if self.root.is_some() {
            self.queues.push(Default::default());
        }
    }
    #[cfg(unix)]
    pub(crate) fn synchronous(&mut self) {
        self.queues.clear();
    }
    /// На Windows отдаём проверенные данные ZIP фоновым писателям.
    #[cfg(windows)]
    pub(crate) fn zip_pipeline(&mut self) {
        if self.root.is_some() {
            let count = crate::classic_output::zip_workers();
            self.queues.resize_with(count, Default::default);
        }
    }
    /// В малом Solid-блоке на Mac не ждём заполнения пакета из 12 файлов.
    #[cfg(target_os = "macos")]
    pub(crate) fn seven_pipeline(&mut self, entries: usize, compact: bool) {
        self.compact_seven = compact && entries >= 2;
    }

    /// В малом дереве распределяем записи сразу, включая файлы до 1 МиБ.
    /// Длинные списки сохраняют группировку и прежний размер очереди.
    #[cfg(windows)]
    pub(crate) fn seven_pipeline(&mut self, entries: usize, compact: bool) {
        if self.root.is_none() || entries < 2 || (!compact && entries < 8) {
            return;
        }
        self.compact_seven = compact;
        let count = crate::classic_output::seven_writers(compact, entries);
        self.queues.resize_with(count, Default::default);
    }
    /// Резервирует общий лимит до передачи обычного файла отдельному получателю.
    pub(crate) fn reserve_zip(&mut self, size: u64) -> Result<&'a Path> {
        self.left = self.left.checked_sub(size).context("ZIP size limit")?;
        self.root.context("missing ZIP root")
    }

    pub(crate) fn independent_zip(&self) -> bool {
        self.root.is_some()
            && (cfg!(unix) || !self.queues.is_empty())
            && !self.list
            && self.receiver.is_none()
    }

    pub(crate) fn finish(self) -> Result<()> {
        #[cfg(any(windows, target_os = "linux"))]
        drop(self.directory);
        for mut q in self.queues {
            q.finish()?;
        }
        if let Some(root) = self.root {
            // Все исходные файлы уже закрыты. Символьных ссылок ещё нет.
            let fat = !self.hardlinks.is_empty() && crate::portable_links::enabled(root)?;
            for (name, target) in self.hardlinks {
                let original = root.join(target);
                ensure!(
                    original.symlink_metadata()?.is_file(),
                    "invalid TAR hard link"
                );
                let path = root.join(&name);
                if fat {
                    crate::portable_links::copy(&original, &path)?;
                    crate::portable_links::notice(true, &name);
                } else {
                    fs::create_dir_all(path.parent().context("missing parent")?)?;
                    fs::hard_link(original, path)?;
                }
            }
            self.links.restore(root)?;
        }
        // Только после создания всех детей и ссылок, иначе mtime изменится.
        if let Some(root) = self.root {
            for (name, meta) in self.directories {
                let path = root.join(name);
                if let Some(time) = meta.modified {
                    std::fs::set_times(&path, std::fs::FileTimes::new().set_modified(time))?;
                }
                #[cfg(unix)]
                if let Some(mode) = meta.mode {
                    use std::os::unix::fs::PermissionsExt;
                    // Не лишаем владельца доступа к рабочему каталогу при откате.
                    let allowed = path.symlink_metadata()?.permissions().mode();
                    fs::set_permissions(
                        path,
                        fs::Permissions::from_mode(0o700 | (mode & allowed & 0o055)),
                    )?;
                }
            }
        }
        Ok(())
    }
    fn ensure_parent(&mut self, p: &Path) -> Result<()> {
        let parent = p.parent().context("no parent")?;
        // Получатель работает в закрытом дереве. Ссылки появляются только в finish.
        if self.parent != parent {
            fs::create_dir_all(parent)?;
            self.parent = parent.to_owned();
        }
        Ok(())
    }
    fn create_file(&mut self, p: &Path, size: u64) -> Result<File> {
        #[cfg(not(windows))]
        let _ = size;
        self.ensure_parent(p)?;
        #[cfg(windows)]
        let file = self.directory.create_sized(p, size)?;
        #[cfg(target_os = "linux")]
        let file = self.directory.create(p)?;
        #[cfg(not(any(windows, target_os = "linux")))]
        let file = File::create_new(p)?;
        Ok(file)
    }
    /// Создаёт файл в закрытом дереве после проверки имени и локального лимита.
    fn create_member_output(
        &mut self,
        name: &str,
        size: u64,
        overlapped: bool,
        mode: Option<u32>,
    ) -> Result<File> {
        crate::control::checkpoint()?;
        let name = Self::checked_name(name)?;
        self.left = self.left.checked_sub(size).context("archive size limit")?;
        let path = self.root.context("missing archive root")?.join(name);
        crate::progress::report(name, size);
        #[cfg(not(target_os = "linux"))]
        let _ = mode;
        #[cfg(not(windows))]
        {
            let _ = overlapped;
            // У соседних задач ZIP часто разные родители. Эксклюзивное
            // создание в закрытом дереве экономит mkdir и открытие каталога.
            #[cfg(target_os = "linux")]
            {
                use std::os::unix::fs::OpenOptionsExt;
                // Для обычного файла сразу сужаем права, сохраняя umask.
                // Итоговую проверку и восстановление исполняемости выполняет stamp.
                let initial = mode
                    .filter(|m| m & 0o111 == 0)
                    .map_or(0o666, |m| 0o400 | (m & 0o644));
                match File::options()
                    .write(true)
                    .create_new(true)
                    .mode(initial)
                    .open(&path)
                {
                    Err(e) if e.kind() == io::ErrorKind::NotFound => (),
                    result => return Ok(result?),
                }
            }
            self.create_file(&path, size)
        }
        #[cfg(windows)]
        {
            // Соседние группы могут уже открыть каталог. Создаём его только
            // после подтверждённого отсутствия, остальные ошибки передаём сразу.
            let open = |dir: &mut crate::output::platform::Directory| {
                if overlapped {
                    dir.create_overlapped(&path, size)
                } else {
                    dir.create_buffered(&path, size)
                }
            };
            match open(&mut self.directory) {
                Err(e) if e.kind() == io::ErrorKind::NotFound => {
                    self.ensure_parent(&path)?;
                    Ok(open(&mut self.directory)?)
                }
                result => Ok(result?),
            }
        }
    }
    /// Записывает проверенные байты синхронно, не удерживая исходный буфер.
    pub(crate) fn write_file_slice(
        &mut self,
        name: &str,
        meta: MemberMeta,
        data: &[u8],
    ) -> Result<()> {
        let mut file = self.create_member_output(name, data.len() as u64, false, meta.mode)?;
        file.write_all(data)?;
        meta.stamp(&file)?;
        Ok(())
    }
    /// Для IOCP передаёт буфер порту до завершения записи.
    #[cfg(windows)]
    pub(crate) fn write_verified_zip(
        &mut self,
        name: &str,
        meta: MemberMeta,
        data: &mut Vec<u8>,
        writes: Option<&mut crate::zip_iocp::Writes>,
    ) -> Result<()> {
        if !data.is_empty()
            && let Some(queue) = writes
        {
            let file = self.create_member_output(name, data.len() as u64, true, meta.mode)?;
            queue.submit(file, data, meta)?;
            return Ok(());
        }
        self.write_file_slice(name, meta, data)
    }
    fn checked_name(name: &str) -> Result<&str> {
        let name = name.strip_prefix("./").unwrap_or(name);
        for part in name.split('/') {
            validate(part)?
        }
        Ok(name)
    }
    pub(crate) fn entry(
        &mut self,
        name: &str,
        dir: bool,
        size: u64,
        meta: MemberMeta,
        input: &mut dyn Read,
    ) -> Result<()> {
        crate::control::checkpoint()?;
        let name = name.trim_end_matches('/');
        if name == "." && dir {
            return Ok(());
        }
        let name = Self::checked_name(name)?;
        ensure!(size <= self.left && (!dir || size == 0));
        crate::progress::report(name, size);
        self.left -= size;
        if let Some(receiver) = &mut self.receiver {
            let mut data = input.take(size + 1);
            receiver(name, dir, size, meta, &mut data)?;
            ensure!(
                data.limit() == 1 && data.read(&mut [0])? == 0,
                "invalid stream length"
            );
            return Ok(());
        }
        if self.list {
            println!("{size}\t{name}")
        }
        #[cfg(any(windows, target_os = "macos"))]
        let compact = self.compact_seven;
        #[cfg(not(any(windows, target_os = "macos")))]
        let compact = false;
        if !dir
            && size <= if compact { 1 << 20 } else { 128 << 10 }
            && let Some(root) = self.root
            && !self.queues.is_empty()
        {
            read_small(input, size, &mut self.buffer)?;
            // На NTFS соседние файлы одной папки обслуживает один писатель.
            // Группа ограничена, чтобы большая одиночная папка тоже распаковывалась параллельно.
            let group = if compact {
                1
            } else {
                crate::classic_output::GROUP
            };
            #[cfg(windows)]
            {
                let parent = root.join(
                    std::path::Path::new(name)
                        .parent()
                        .context("missing parent")?,
                );
                if self.parent != parent {
                    fs::create_dir_all(&parent)?;
                    self.parent = parent;
                    // Следующая папка не должна ждать занятого писателя предыдущей.
                    self.turn = self.turn.next_multiple_of(group) % (self.queues.len() * group);
                }
            }
            let worker = self.turn / group;
            self.turn = (self.turn + 1) % (self.queues.len() * group);
            return self.queues[worker].push(root, name, &mut self.buffer, meta, compact);
        }
        let mut out = if let Some(root) = self.root {
            let p = root.join(name);
            if dir {
                fs::create_dir_all(&p)?;
                if meta.modified.is_some() || meta.mode.is_some() {
                    self.directory_bytes += name.len() + 64;
                    ensure!(
                        self.directory_bytes <= crate::index::LIMIT,
                        "directory metadata limit"
                    );
                    self.directories.push((name.to_owned(), meta));
                }
                self.parent = p;
                return Ok(());
            }
            Some(self.create_file(&p, size)?)
        } else {
            None
        };
        let mut discard = io::sink();
        let writer: &mut dyn Write = match out.as_mut() {
            Some(f) => f,
            None => &mut discard,
        };
        // Одно обращение к ФС для коротких файлов, включая записи на границе блоков.
        if size <= 128 << 10 {
            read_small(input, size, &mut self.buffer)?;
            writer.write_all(&self.buffer)?;
        } else {
            copy_large(input, writer, size, &mut self.buffer)?;
        }
        if let Some(file) = out {
            meta.stamp(&file)?;
        }
        Ok(())
    }
}
pub(crate) fn extract(
    kind: Format,
    file: impl Read + io::Seek + Send + 'static,
    root: Option<&Path>,
    list: bool,
    password: Option<&[u8]>,
) -> Result<()> {
    let mut sink = Sink::new(root, list);
    visit(kind, file, password, &mut sink)?;
    sink.finish()
}
/// Проверяет тип записи до передачи файловому получателю.
pub(crate) fn seven_entry(sink: &mut Sink, e: &ArchiveEntry, r: &mut dyn Read) -> io::Result<bool> {
    if e.is_anti_item() {
        return Err(io::Error::other("anti item"));
    }
    if e.has_windows_attributes && e.windows_attributes >> 28 == 0xa {
        sink.link(e.name(), e.size(), MemberMeta::seven(e), r)
            .map_err(io::Error::other)?;
        return Ok(true);
    }
    sink.entry(
        e.name(),
        e.is_directory(),
        e.size(),
        MemberMeta::seven(e),
        r,
    )
    .map_err(io::Error::other)?;
    Ok(true)
}
pub(crate) fn visit(
    kind: Format,
    file: impl Read + io::Seek + Send + 'static,
    password: Option<&[u8]>,
    sink: &mut Sink,
) -> Result<()> {
    let stream: Box<dyn Read> = match kind {
        Format::Seven => {
            let pw = if let Some(p) = password {
                Password::new(std::str::from_utf8(p)?)
            } else {
                Password::empty()
            };
            let mut a = ArchiveReader::new(file, pw)?;
            // Перекрываем декодирование Solid с созданием мелких файлов на NTFS.
            #[cfg(windows)]
            sink.seven_pipeline(a.archive().files.len(), false);
            a.extract_entries(|e, r| seven_entry(sink, e, r))?;
            return Ok(());
        }
        _ => decoder(kind, file)?,
    };
    crate::tar_reader::visit(stream, |name, dir, size, meta, data| {
        if meta.is_hardlink() && !sink.forwarding() {
            if sink.root.is_some() {
                let mut target = String::new();
                data.read_to_string(&mut target)?;
                sink.directory_bytes += name.len() + target.len() + 64;
                ensure!(sink.directory_bytes <= crate::index::LIMIT);
                sink.hardlinks.push((name.to_owned(), target));
            }
            if sink.list {
                println!("0\t{name}")
            }
        } else if meta.is_link() {
            sink.link(name, size, meta, data)?
        } else {
            sink.entry(name, dir, size, meta, data)?;
        }
        Ok(false)
    })?;
    Ok(())
}

pub(crate) fn decoder(kind: Format, file: impl Read + 'static) -> Result<Box<dyn Read>> {
    Ok(match kind {
        Format::Tar => Box::new(file),
        Format::Gzip => Box::new(crate::codecs::gzip::Gzip::new(io::BufReader::new(file))),
        Format::Bzip => zyl_codecs::backends::bzip(file, true),
        Format::Xz => Box::new(crate::codecs::xz::Reader::new(io::BufReader::new(file))),
        Format::Zstd => zyl_codecs::backends::zstandard(file)?,
        Format::Lz4 => Box::new(zyl_codecs::lz4::FrameDecoder::new(file)),
        _ => anyhow::bail!("invalid container"),
    })
}
/// Проверяет одиночный сжатый файл до конца потока без создания распакованной копии.
/// Для архивов проверяет все записи доступным декодером.
pub fn check_stream(src: &Path, password: Option<&[u8]>) -> Result<()> {
    if format(src).is_ok()
        || crate::external::handles(src)
        || src.extension().is_some_and(|e| e == "001")
    {
        return crate::unpack(src, None, false, password);
    }
    ensure!(password.is_none());
    let mut input = decoder(single_format(src)?, File::open(src)?)?;
    let mut buf = [0; 65536];
    loop {
        crate::control::checkpoint()?;
        if input.read(&mut buf)? == 0 {
            return Ok(());
        }
    }
}
pub(crate) fn standalone(src: &Path) -> bool {
    format(src).is_err() && single_format(src).is_ok()
}
pub(crate) fn single_format(src: &Path) -> Result<Format> {
    let suffix = src
        .extension()
        .and_then(|s| s.to_str())
        .context("extension")?;
    if suffix.eq_ignore_ascii_case("gzip") {
        return Ok(Format::Gzip);
    }
    let kind = format(Path::new(&format!("file.tar.{suffix}")))?;
    ensure!(matches!(
        kind,
        Format::Gzip | Format::Bzip | Format::Xz | Format::Zstd | Format::Lz4
    ));
    Ok(kind)
}
/// Сжимает либо распаковывает одиночный поток без промежуточного TAR.
pub fn single(src: &Path, dest: &Path, level: u32, compress: bool) -> Result<()> {
    ensure!(level <= 9);
    if let Some(ext) = (if compress { dest } else { src })
        .extension()
        .and_then(|x| x.to_str())
    {
        let kind = ext.to_ascii_lowercase();
        if matches!(kind.as_str(), "lzma" | "lzma2" | "deflate") {
            return crate::codecs::file(&kind, src, dest, compress, level);
        }
    }
    let kind = single_format(if compress { dest } else { src })?;
    let mut tmp = tempfile::NamedTempFile::new_in(crate::parent(dest)?)?;
    if compress {
        encode(kind, src, tmp.as_file_mut(), level, false)?
    } else {
        let mut input = decoder(kind, File::open(src)?)?;
        io::copy(&mut input, tmp.as_file_mut())?;
    }
    tmp.as_file().sync_all()?;
    tmp.persist_noclobber(dest)?;
    Ok(())
}

/// Настраивает единый профиль записи контейнера и шифрования заголовка.
pub(crate) fn seven_writer<'a, W: Write + io::Seek>(
    out: &'a mut W,
    level: u32,
    password: Option<&[u8]>,
) -> Result<ArchiveWriter<&'a mut W>> {
    ArchiveWriter::new(
        out,
        level,
        password
            .map(std::str::from_utf8)
            .transpose()?
            .map(Password::new),
    )
}

// Не доверяем расширению. Для небольших элементов стоимость второго
// обращения к файлу выше ожидаемой экономии от преобразования переходов.
fn branch_method(file: &mut File, size: u64) -> io::Result<Option<Arch>> {
    use std::io::Seek;
    use zyl_codecs::branch::Arch;
    if size < 65536 {
        return Ok(None);
    }
    let mut prefix = [0; 4096];
    file.read_exact(&mut prefix)?;
    file.rewind()?;
    Ok(Arch::detect(&prefix))
}
