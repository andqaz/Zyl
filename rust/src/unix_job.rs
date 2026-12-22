// SPDX-License-Identifier: MIT
//! Протокол заданий AppKit и GTK. Разрешает запуск с выбранного тома
//! и отличает недоступную папку назначения от ошибок входного архива.
use anyhow::{Result, ensure};
use rustix::fs::{Access, access};
use std::path::Path;

pub(super) fn dispatch(args: &[String]) -> Result<()> {
    let [mode, src, rest @ ..] = args else {
        return super::execute(args);
    };
    let path = Path::new(src);
    let mut normalized;
    let input = if matches!(
        mode.as_str(),
        "catalog"
            | "extract"
            | "selection"
            | "export"
            | "test"
            | "nested"
            | "save-entry"
            | "convert"
            | "stream-selection"
    ) && let Some(ext) = path.extension().and_then(|v| v.to_str())
        && ext.len() >= 3
        && ext.bytes().all(|x| x.is_ascii_digit())
        && let Ok(part) = ext.parse::<u32>()
        && (2..=100000).contains(&part)
        && format!("{part:03}") == ext
        && path.with_extension("").extension().is_some_and(|s| {
            ["zip", "7z", "zyl"]
                .iter()
                .any(|kind| s.eq_ignore_ascii_case(kind))
        }) {
        ensure!(path.symlink_metadata()?.is_file(), "missing volume");
        let first = path.with_extension("001");
        ensure!(first.symlink_metadata()?.is_file(), "missing first volume");
        normalized = args.to_vec();
        normalized[1] = first.to_string_lossy().into_owned();
        &normalized
    } else {
        args
    };
    let result = super::execute(input);
    if result.is_err()
        && matches!(
            mode.as_str(),
            "pack"
                | "pack-list"
                | "extract"
                | "selection"
                | "export"
                | "repair"
                | "convert"
                | "save-entry"
                | "nested"
        )
        && let Some(dest) = rest.first().map(Path::new)
        && let Some(folder) = if dest.is_dir() {
            Some(dest)
        } else {
            dest.parent()
        }
        && matches!(
            access(folder, Access::WRITE_OK | Access::EXEC_OK),
            Err(rustix::io::Errno::ACCESS | rustix::io::Errno::ROFS)
        )
    {
        eprintln!("ZYL_DESTINATION_DENIED");
    }
    result
}
