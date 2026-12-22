// SPDX-License-Identifier: MIT
//! Разбор общих аргументов оконных клиентов. Всё после разделителя остаётся путями.
use anyhow::{Context, Result, ensure};
use std::{fs::File, io::Read, path::Path};
pub(super) struct Desktop {
    pub smart: bool,
    pub wrap: bool,
    pub password: bool,
}
fn encrypted(p: &str) -> bool {
    let mut head = [0; 8];
    File::open(p)
        .and_then(|mut f| f.read_exact(&mut head))
        .is_ok()
        && &head == b"ZYL\x1aE\x01\r\n"
}
pub(super) fn prepare(args: &mut Vec<String>) -> Result<Desktop> {
    let mut options = Desktop {
        smart: false,
        wrap: false,
        password: false,
    };
    let Some(cmd) = args.first().cloned() else {
        return Ok(options);
    };
    let n = match cmd.as_str() {
        "repair" | "pack" | "extract" | "read" | "compress" | "sfx-zyl" => 2,
        "edit-zyl" | "add" => 3,
        "compare" => 2,
        "update-zip" => 5,
        "edit-container" => 4,
        "replace" | "replace-member" => 4,
        "catalog" | "encrypted-members" | "list" | "check-stream" => 1,
        _ => return Ok(options),
    };
    ensure!(args.len() > n, "missing arguments");
    let paths = args.split_off(args.len() - n);
    let mut i = 1;
    let mut files = false;
    let mut progress = false;
    while i < args.len() {
        match args[i].as_str() {
            "--" if matches!(cmd.as_str(), "edit-zyl" | "sfx-zyl") => {
                i += 1;
                continue;
            }
            "--" => ensure!(i + 1 == args.len(), "invalid separator"),
            "-progress" => progress = true,
            "-progress-files" => files = true,
            "-smart" if cmd == "extract" => options.smart = true,
            "-wrap" if cmd == "extract" => options.wrap = true,
            "-password" | "-password-stdin" | "--password-stdin" => options.password = true,
            "-cp" | "-j" => {
                let value = args
                    .get(i + 1)
                    .context("missing number")?
                    .parse::<usize>()?;
                if args[i] == "-j" {
                    ensure!(value <= 8);
                    if value > 0 {
                        rayon::ThreadPoolBuilder::new()
                            .num_threads(value)
                            .build_global()?
                    }
                } else {
                    zyl_rs::zip_names::set_codepage(value.try_into()?)?
                }
                args.remove(i + 1);
            }
            "-volume" if cmd == "pack" => {
                let v = args.get(i + 1).context("volume")?.parse::<u64>()?;
                if v == 0 {
                    args.remove(i + 1);
                } else {
                    args[i + 1] = format!("{v}MiB");
                    i += 2;
                    continue;
                }
            }
            _ => {
                i += 1;
                continue;
            }
        }
        args.remove(i);
    }
    if matches!(
        cmd.as_str(),
        "check-stream" | "catalog" | "read" | "extract" | "edit-zyl" | "sfx-zyl"
    ) {
        // Сигнатура зашифрованного ZYL неприменима к обычному 7z.
        #[cfg(windows)]
        if !(cmd == "extract"
            && Path::new(&paths[0])
                .extension()
                .is_some_and(|e| e.eq_ignore_ascii_case("7z")))
        {
            options.password |= encrypted(&paths[0])
        }
        #[cfg(not(windows))]
        {
            options.password |= encrypted(&paths[0])
        }
    }
    if progress || files {
        let total = if progress {
            let src = Path::new(&paths[0]);
            if src.is_file() {
                src.metadata()?.len()
            } else {
                zyl_rs::source_size(src)?
            }
        } else {
            0
        };
        zyl_rs::progress::start(files, progress, total);
    }
    args.extend(paths);
    Ok(options)
}
