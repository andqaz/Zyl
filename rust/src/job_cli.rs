// SPDX-License-Identifier: MIT
//! Локальные операции клиентов AppKit и GTK. Первая строка stdin содержит пароль.
use anyhow::{Result, bail, ensure};
use std::{
    io::{self, BufRead, Read},
    path::Path,
};
use zyl_rs::{control, jobs, progress};
#[cfg(unix)]
#[path = "unix_job.rs"]
mod unix;

pub(super) fn run(args: &[String]) -> Result<()> {
    #[cfg(unix)]
    {
        unix::dispatch(args)
    }
    #[cfg(windows)]
    execute(args)
}
fn execute(args: &[String]) -> Result<()> {
    if let [mode, plan] = args
        && mode == "queue"
    {
        control::listen();
        return jobs::queue(Path::new(plan));
    }
    let [mode, source, rest @ ..] = args else {
        bail!("missing job")
    };
    let src = Path::new(source);
    if let Ok(page) = std::env::var("ZYL_ENCODING")
        && !page.is_empty()
    {
        zyl_rs::zip_names::set_codepage(page.parse()?)?;
    }
    let mut secret = zeroize::Zeroizing::new(vec![]);
    ensure!(
        io::stdin().lock().take(4099).read_until(10, &mut secret)? > 0 && secret.pop() == Some(10),
        "missing password line"
    );
    if secret.last() == Some(&13) {
        secret.pop();
    }
    let password = (!secret.is_empty()).then_some(secret.as_slice());
    control::listen();
    let level: i32 = std::env::var("ZYL_LEVEL")
        .unwrap_or_else(|_| "5".to_owned())
        .parse()?;
    let threads = std::env::var("ZYL_PACK_THREADS")
        .unwrap_or_else(|_| "0".to_owned())
        .parse::<usize>()?;
    ensure!(threads <= 128);
    if threads > 0 {
        rayon::ThreadPoolBuilder::new()
            .num_threads(threads)
            .build_global()?
    }
    let _selection;
    let (src, mode) = if mode == "pack-list" {
        let [dest] = rest else {
            bail!("missing destination")
        };
        _selection = zyl_rs::edit::selection(src, Path::new(dest))?;
        (_selection.path(), "pack")
    } else {
        (src, mode.as_str())
    };
    let reports = matches!(mode, "pack" | "extract" | "repair" | "convert");
    #[cfg(unix)]
    if mode == "batch" {
        progress::start(true, true, src.metadata()?.len());
    }
    if reports {
        progress::start(true, true, zyl_rs::source_size(src)?)
    }
    match (mode, rest) {
        ("manifest", [dest]) => zyl_rs::checksums::save_manifest(src, Path::new(dest))?,
        ("batch", [plan]) => zyl_rs::edit::batch(src, Path::new(plan), level, password)?,
        ("pack", [dest]) => {
            let width = std::env::var("ZYL_MAC_VOLUME")
                .unwrap_or_else(|_| "0".to_owned())
                .parse::<u64>()?;
            ensure!(width <= 1 << 30);
            let target = Path::new(dest);
            if dest.to_ascii_lowercase().ends_with(".cab") {
                ensure!(password.is_none() && width == 0);
                let skip = std::env::var("ZYL_MAC_SKIP_EMPTY_DIRS").is_ok_and(|v| v == "1");
                let verify = std::env::var("ZYL_MAC_VERIFY").is_ok_and(|v| v == "1");
                zyl_rs::cab::create(src, target, level.try_into()?, skip, verify)?
            } else if dest.to_ascii_lowercase().ends_with(".zyl") {
                let parity = if std::env::var("ZYL_MAC_RECOVERY").is_ok_and(|v| v == "1") {
                    Some(
                        std::env::var("ZYL_PARITY")
                            .unwrap_or_else(|_| "2".into())
                            .parse()?,
                    )
                } else {
                    None
                };
                let solid = std::env::var("ZYL_MAC_SOLID").is_ok_and(|v| v == "1");
                jobs::snapshot(src, target, level, password, width << 20, solid, parity)?
            } else if dest.to_ascii_lowercase().ends_with(".7z") {
                let solid = std::env::var("ZYL_MAC_SOLID").map_or(level == 1, |v| v == "1");
                let ppmd = std::env::var("ZYL_PPMD").is_ok_and(|v| v == "1");
                zyl_rs::pack_seven_profile(
                    src,
                    target,
                    level,
                    password,
                    zyl_rs::SevenProfile { solid, ppmd },
                    (width > 0).then_some(width << 20),
                )?;
                if std::env::var("ZYL_MAC_VERIFY").is_ok_and(|v| v == "1") {
                    let first = format!("{dest}.001");
                    zyl_rs::unpack(
                        if width > 0 { Path::new(&first) } else { target },
                        None,
                        false,
                        password,
                    )?;
                }
            } else if width > 0 {
                zyl_rs::volumes::pack(src, target, level, width << 20, password)?
            } else {
                jobs::convert(src, target, level, password, false)?
            }
        }
        ("stream-selection", [dest, plan]) => {
            jobs::selection(src, Path::new(dest), Path::new(plan), password)?
        }
        ("convert" | "convert-file", [dest]) => {
            jobs::convert(src, Path::new(dest), level, password, true)?
        }
        #[cfg(unix)]
        ("extract", [dest]) => jobs::extract(src, Path::new(dest), None, password)?,
        #[cfg(unix)]
        ("selection" | "export", [dest, plan]) => jobs::extract(
            src,
            Path::new(dest),
            Some((Path::new(plan), mode == "export")),
            password,
        )?,
        #[cfg(windows)]
        ("extract", [dest])
            if std::env::var("ZYL_PORTABLE_METADATA").is_ok_and(|s| s == "Enabled")
                && source.to_ascii_lowercase().ends_with(".zyl") =>
        {
            zyl_rs::extract_metadata(src, Path::new(dest), password, false)?
        }
        #[cfg(windows)]
        ("extract", [dest]) => zyl_rs::unpack(src, Some(Path::new(dest)), false, password)?,
        #[cfg(windows)]
        ("selection" | "export", [dest, plan]) => {
            jobs::selection(src, Path::new(dest), Path::new(plan), password)?
        }
        ("nested", [dest, key]) => jobs::nested(src, Path::new(dest), key, password)?,
        ("save-entry", [dest, key]) => jobs::save_entry(src, Path::new(dest), key, password)?,
        ("repair", [dest]) if dest.to_ascii_lowercase().ends_with(".zip") => {
            ensure!(password.is_none(), "encrypted ZIP repair unavailable");
            let (good, bad) = zyl_rs::zip_repair::recover(src, Path::new(dest))?;
            println!("RECOVERED {good} SKIPPED {bad}");
        }
        ("repair", [dest]) => zyl_rs::recovery::repair(src, Path::new(dest), password)?,
        ("test", []) => zyl_rs::check_stream(src, password)?,
        #[cfg(unix)]
        ("catalog", []) => zyl_rs::viewer::desktop_catalog(src, password)?,
        #[cfg(windows)]
        ("catalog", []) => zyl_rs::viewer::catalog(src, password, None)?,
        ("compare", [dir, stage]) => zyl_rs::zip_plan::compare(
            src,
            Path::new(dir),
            Some(&Path::new(stage).join("plan")),
            password,
        )?,
        ("sync", [dest, stage]) => {
            let stage = Path::new(stage);
            let folder = std::fs::read_to_string(stage.join("folder"))?;
            zyl_rs::zip_update::update(
                src,
                Path::new(&folder),
                &stage.join("plan"),
                &stage.join("selection"),
                Path::new(dest),
            )?
        }
        ("hash", [algo]) => println!("{}", zyl_rs::checksums::hash(src, algo)?),
        ("audit", [manifest]) => {
            zyl_rs::checksums::manifest(src, Some(Path::new(manifest)), false)?
        }
        _ => bail!("unsupported desktop operation"),
    }
    progress::finish();
    Ok(())
}
