//! Отложенное восстановление относительных ссылок ZIP, 7z и TAR.
//! Декодер завершает запись обычных файлов прежде, чем появляются ссылки.
//! Разрешены только цели внутри проверенного дерева без переходов через ссылки.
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

    pub(crate) fn restore(self, root: &Path) -> Result<()> {
        #[cfg(unix)]
        if self.skipped != 0 {
            crate::control::confirm_links(self.skipped)?;
        }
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
            #[cfg(unix)]
            std::os::unix::fs::symlink(dest, path)?;
            #[cfg(windows)]
            {
                let result = crate::links::windows_link(&path, &dest);
                result.context(
                    "Cannot create a symbolic link. Check permissions or Windows Developer Mode",
                )?;
            }
        }
        Ok(())
    }
}
