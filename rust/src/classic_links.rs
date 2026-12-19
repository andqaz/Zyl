//! Отложенное восстановление относительных ссылок ZIP, 7z и TAR.
//! Декодер завершает запись обычных файлов прежде, чем появляются ссылки.
//! Цепочки разрешаются от существующей цели к ссылке в закрытом дереве распаковки.
use anyhow::{Context, Result, ensure};
use std::{fs, io::Read, path::Path};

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
    let value = fs::read_link(path)?
        .into_os_string()
        .into_string()
        .map_err(|_| anyhow::anyhow!("non UTF-8 link"))?;
    #[cfg(windows)]
    let value = value.replace('\\', "/");
    ensure!(
        value.len() <= MAX_TARGET && crate::links::safe(name, &value),
        "unsafe link"
    );
    Ok(value)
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
    ) -> Result<()> {
        ensure!((1..=MAX_TARGET as u64).contains(&size));
        for part in name.split('/') {
            crate::validate(part)?;
        }
        let mut dest = String::new();
        reader.take(size + 1).read_to_string(&mut dest)?;
        ensure!(dest.len() as u64 == size, "invalid link size");
        if !crate::links::safe(name, &dest) {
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

    #[cfg(unix)]
    pub(crate) fn restore(self, root: &Path) -> Result<()> {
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
        self.restore_unix(root)
    }

    #[cfg(unix)]
    fn restore_unix(self, root: &Path) -> Result<()> {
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
                std::os::unix::fs::symlink(dest, path)?;
            }
            if deferred.is_empty() {
                return Ok(());
            }
            ensure!(deferred.len() < count, "missing or cyclic link target");
            pending = deferred;
        }
        anyhow::bail!("link chain too long")
    }

    #[cfg(windows)]
    pub(crate) fn restore(self, root: &Path) -> Result<()> {
        // Проверяем все пути до создания первой ссылки. Даже два конфликтующих
        // имени не должны направить последующий mkdir или open вне дерева.
        for (name, dest) in &self.items {
            crate::control::checkpoint()?;
            let path = root.join(name);
            let dir = path.parent().context("no parent")?;
            fs::create_dir_all(dir)?;
            ensure!(
                !path.try_exists()? && dir.join(dest).try_exists()?,
                "missing link target or name conflict"
            );
        }
        for (name, dest) in self.items {
            let path = root.join(name);
            crate::links::windows_link(&path, &dest).context(
                "Cannot create a symbolic link. Check permissions or Windows Developer Mode",
            )?;
        }
        Ok(())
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
            links.record(name, target.len() as u64, &mut target.as_bytes(), true)?;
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
            links.record(name, 1, &mut target.as_bytes(), true)?;
        }
        assert!(links.restore(temp.path()).is_err());
        assert_eq!(fs::read_dir(temp.path())?.count(), 0);
        Ok(())
    }
}
