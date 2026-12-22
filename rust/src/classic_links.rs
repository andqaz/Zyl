//! Отложенное восстановление относительных ссылок ZIP, 7z и TAR.
//! Декодер завершает запись обычных файлов прежде, чем появляются ссылки.
//! Цепочки разрешаются от существующей цели к ссылке в закрытом дереве распаковки.
use anyhow::{Context, Result, ensure};
use std::{
    fs,
    io::{self, Read},
    path::Path,
};

pub(crate) const ATTRIBUTES: u32 = (0o120777 << 16) | 0x8000;
const MAX_TARGET: usize = 4096;

thread_local! {
    static PROMPT:std::cell::Cell<bool>=const { std::cell::Cell::new(false) };
}

/// Разрешает вопрос только на время полной распаковки в оконном клиенте.
#[cfg(unix)]
pub(crate) fn interactive(f: impl FnOnce() -> Result<()>) -> Result<()> {
    struct Reset(bool);
    impl Drop for Reset {
        fn drop(&mut self) {
            PROMPT.with(|flag| flag.set(self.0));
        }
    }
    let enabled =
        cfg!(target_os = "macos") || std::env::var_os("ZYL_REPORT_LINKS").is_some_and(|v| v == "1");
    let _reset = Reset(PROMPT.with(|flag| flag.replace(enabled)));
    f()
}

pub(crate) fn target(path: &Path, name: &str) -> Result<String> {
    let value = read_target(path)?;
    ensure!(crate::links::safe(name, &value), "unsafe link");
    Ok(value)
}

fn read_target(path: &Path) -> Result<String> {
    let value = fs::read_link(path)?
        .into_os_string()
        .into_string()
        .map_err(|_| anyhow::anyhow!("non UTF-8 link"))?;
    #[cfg(windows)]
    let value = value.replace('\\', "/");
    ensure!(value.len() <= MAX_TARGET, "unsafe link");
    Ok(value)
}

/// Считает пропуски в пределах одной упаковки. Ошибки чтения не маскируются.
#[derive(Default)]
pub(crate) struct PackLinks(usize);

impl PackLinks {
    /// Проверяет каждый компонент до перехода к следующему. Не открывает внешнюю цель
    /// даже для цепочек вида python -> python3 -> /usr/bin/python3.
    pub(crate) fn resolve(&mut self, path: &Path, name: &str) -> Result<Option<String>> {
        let dest = read_target(path)?;
        let mut current = path.to_owned();
        let mut depth = name.matches('/').count();
        let mut rest = std::collections::VecDeque::new();
        let mut next = dest.clone();
        let mut hops = 0;
        'chain: loop {
            hops += 1;
            if hops > 40 || !crate::links::safe_at_depth(depth, &next) {
                break;
            }
            current.pop();
            for part in next.split('/').rev() {
                if !matches!(part, "" | ".") {
                    rest.push_front(part.to_owned());
                }
            }
            while let Some(part) = rest.pop_front() {
                if part == ".." {
                    if depth == 0 {
                        break 'chain;
                    }
                    current.pop();
                    depth -= 1;
                    continue;
                }
                current.push(part);
                let meta = match fs::symlink_metadata(&current) {
                    Ok(meta) => meta,
                    Err(e) if e.kind() == io::ErrorKind::NotFound => break 'chain,
                    Err(e) => return Err(e.into()),
                };
                if meta.is_symlink() {
                    next = read_target(&current)?;
                    continue 'chain;
                }
                #[cfg(windows)]
                {
                    use std::os::windows::fs::MetadataExt;
                    use windows_sys::Win32::Storage::FileSystem::FILE_ATTRIBUTE_REPARSE_POINT;
                    if meta.file_attributes() & FILE_ATTRIBUTE_REPARSE_POINT != 0 {
                        break 'chain;
                    }
                }
                depth += 1;
            }
            return Ok(Some(dest));
        }
        self.0 += 1;
        Ok(None)
    }

    /// Одна строка протокола на задание, без имён и путей из архива.
    pub(crate) fn report(self) {
        if self.0 != 0 {
            eprintln!(
                "warning: skipped external or unresolved symbolic links: {}",
                self.0
            );
            crate::progress::skipped_links(self.0);
        }
    }
}

#[derive(Default)]
pub(crate) struct Deferred {
    items: Vec<(String, String)>,
    bytes: usize,
    skipped: usize,
}

impl Deferred {
    pub(crate) fn record(
        &mut self,
        name: &str,
        size: u64,
        reader: &mut dyn Read,
        save: bool,
        root: Option<&Path>,
    ) -> Result<()> {
        ensure!((1..=MAX_TARGET as u64).contains(&size));
        for part in name.split('/') {
            crate::validate(part)?;
        }
        let mut dest = String::new();
        reader.take(size + 1).read_to_string(&mut dest)?;
        ensure!(dest.len() as u64 == size, "invalid link size");
        if !crate::links::safe(name, &dest) {
            if let Some(dir) = root
                && crate::portable_links::enabled(dir)?
            {
                crate::portable_links::notice(false, name);
                return Ok(());
            }
            // Системные пути и служебные ссылки вроде профиля браузера
            // можно пропустить только с явным согласием владельца задания.
            ensure!(
                save && (dest.starts_with('/') || dest.contains(':'))
                    && !dest.contains('\0')
                    && PROMPT.with(|flag| flag.get()),
                "unsafe link"
            );
            self.skipped += 1;
            return Ok(());
        }
        if save {
            self.bytes += name.len() + dest.len() + 64;
            ensure!(self.bytes <= crate::index::LIMIT);
            self.items.push((name.to_owned(), dest));
        }
        Ok(())
    }

    pub(crate) fn restore(self, root: &Path) -> Result<()> {
        #[cfg(unix)]
        if self.skipped != 0 {
            crate::control::confirm_links(self.skipped)?;
        }
        if self.items.is_empty() {
            return Ok(());
        }
        // Проверяем все пути до создания первой ссылки. Даже два конфликтующих
        // имени не должны направить последующий mkdir или open вне дерева.
        for (name, _) in &self.items {
            crate::control::checkpoint()?;
            let path = root.join(name);
            fs::create_dir_all(path.parent().context("no parent")?)?;
            ensure!(
                matches!(path.symlink_metadata(), Err(e) if e.kind() == std::io::ErrorKind::NotFound),
                "link name conflict"
            );
        }
        if crate::portable_links::enabled(root)? {
            return crate::portable_links::restore(
                root,
                self.items.iter().map(|(n, t)| (n.as_str(), t.as_str())),
            );
        }
        self.restore_ordered(root)
    }

    fn restore_ordered(self, root: &Path) -> Result<()> {
        // В .framework ссылка Resources может идти раньше Versions/Current.
        // После создания каталогов не пишем через ссылки. Каждый проход
        // публикует лишь ссылки на уже существующие цели внутри дерева.
        let base = root.canonicalize()?;
        let mut pending = self.items;
        const MAX_PASSES: usize = 40;
        for _ in 0..MAX_PASSES {
            let count = pending.len();
            let mut deferred = Vec::new();
            for (name, dest) in pending {
                crate::control::checkpoint()?;
                let path = base.join(&name);
                let parent = path.parent().context("no parent")?;
                let target = parent.join(&dest);
                if !target.try_exists()? {
                    deferred.push((name, dest));
                    continue;
                }
                ensure!(target.canonicalize()?.starts_with(&base), "unsafe link");
                #[cfg(unix)]
                std::os::unix::fs::symlink(dest, path)?;
                #[cfg(windows)]
                crate::links::windows_link(&path, &dest).context(
                    "Cannot create a symbolic link. Check permissions or Windows Developer Mode",
                )?;
            }
            if deferred.is_empty() {
                return Ok(());
            }
            ensure!(deferred.len() < count, "missing or cyclic link target");
            pending = deferred;
        }
        anyhow::bail!("link chain too long")
    }
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;

    #[test]
    fn framework_links_in_reverse_order() -> Result<()> {
        let temp = tempfile::tempdir()?;
        let root = temp.path();
        fs::create_dir_all(root.join("Versions/A/Resources"))?;
        let mut links = Deferred::default();
        for (name, target) in [
            ("Resources", "Versions/Current/Resources"),
            ("Versions/Current", "A"),
        ] {
            links.record(
                name,
                target.len() as u64,
                &mut target.as_bytes(),
                true,
                None,
            )?;
        }
        links.restore(root)?;
        assert_eq!(
            root.join("Resources").canonicalize()?,
            root.join("Versions/A/Resources").canonicalize()?
        );
        Ok(())
    }

    #[test]
    fn cyclic_links_are_rejected() -> Result<()> {
        let temp = tempfile::tempdir()?;
        let mut links = Deferred::default();
        for (name, target) in [("a", "b"), ("b", "a")] {
            links.record(name, 1, &mut target.as_bytes(), true, None)?;
        }
        assert!(links.restore(temp.path()).is_err());
        assert_eq!(fs::read_dir(temp.path())?.count(), 0);
        Ok(())
    }
}
