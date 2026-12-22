// SPDX-License-Identifier: MIT
//! Командная строка автономного ядра Rust. Не передаёт операции эталонному процессу Go.
mod desktop;
mod job_cli;
use anyhow::{Context, Result, bail, ensure};
use std::path::Path;
pub(crate) fn main() -> Result<()> {
    if zyl_rs::workspace::initialize()? {
        return Ok(());
    }
    let mut args = std::env::args().skip(1).collect::<Vec<_>>();
    if args.first().is_some_and(|cmd| cmd == "archive-map") {
        let [mode, archive, rest @ ..] = &args[1..] else {
            bail!("archive-map <inspect|compare|duplicates|folders> ARCHIVE [PREFIX]");
        };
        ensure!(rest.is_empty() || (mode == "folders" && rest.len() == 1));
        let report = zyl_rs::archive_map::analyze(
            Path::new(archive),
            mode,
            rest.first().map_or("", String::as_str),
        )?;
        serde_json::to_writer(std::io::stdout().lock(), &report)?;
        return Ok(());
    }
    if args
        .first()
        .is_some_and(|c| matches!(c.as_str(), "pack" | "compress"))
        && std::env::var_os("ZYL_WAIT_FOR_OWNER").is_some_and(|s| s == "1")
    {
        use std::io::Read;
        let mut ready = [0];
        std::io::stdin().read_exact(&mut ready)?;
        ensure!(ready == [1], "owner not ready");
    }
    #[cfg(unix)]
    if args.first().is_some_and(|s| s == "desktop-job")
        && let Some(result) = zyl_rs::update::dispatch(&args[1..])
    {
        return result;
    }
    #[cfg(unix)]
    let _activity = zyl_rs::update::activity();
    if args.first().is_some_and(|s| s == "desktop-job") {
        return job_cli::run(&args[1..]);
    }
    if let [cmd, op, kind, level, src, dst] = args.as_slice()
        && cmd == "codec"
    {
        ensure!(matches!(op.as_str(), "encode" | "decode"));
        return zyl_rs::codecs::file(
            kind,
            Path::new(src),
            Path::new(dst),
            op == "encode",
            level.parse()?,
        );
    }
    let options = desktop::prepare(&mut args)?;
    let mut secret = zeroize::Zeroizing::new(Vec::new());
    let explicit = if args.first().is_some_and(|x| {
        x == "format"
            || x == "protect"
            || x == "repair"
            || x == "cat"
            || x == "create"
            || x == "test"
            || x == "classic"
            || matches!(x.as_str(), "repack-stream" | "repack-zip" | "repack-tar")
    }) {
        args.iter().take_while(|s| *s != "--").position(|s| {
            matches!(
                s.as_str(),
                "-password-stdin" | "--password-stdin" | "-encrypt" | "--encrypt"
            )
        })
    } else {
        None
    };
    let password = if options.password || explicit.is_some() {
        use std::io::{BufRead, Read};
        if let Some(i) = explicit {
            args.remove(i);
        }
        std::io::stdin()
            .lock()
            .take(4099)
            .read_until(10, &mut secret)?;
        if secret.last() == Some(&10) {
            secret.pop();
            if secret.last() == Some(&13) {
                secret.pop();
            }
        }
        Some(secret.as_slice())
    } else {
        None
    };
    if args.first().is_some_and(|s| s == "format")
        && let Some(i) = args.iter().position(|s| s == "--")
    {
        args.remove(i);
    }
    let mut a = args.as_slice();
    if a.first().is_some_and(|s| s == "format") {
        a = &a[1..]
    }
    let format_mode = args.first().is_some_and(|v| v == "format");
    match a {
        [cmd] if format_mode && cmd == "version" => println!(
            "zylfmt Rust {} (snapshot 0.12, tree 0.11, dedup 0.8, compact 0.4)",
            env!("CARGO_PKG_VERSION")
        ),
        [cmd, src, dst] if format_mode && cmd == "compact" => {
            ensure!(password.is_none(), "compact does not support encryption");
            zyl_rs::transcode::compact(Path::new(src), Path::new(dst))?
        }
        [cmd, src, dst]
            if format_mode
                && matches!(
                    cmd.as_str(),
                    "fast" | "pack" | "compress" | "dense" | "auto" | "dedup"
                ) =>
        {
            let level = match cmd.as_str() {
                "pack" => "0",
                "fast" => "1",
                "dense" => "9",
                _ => "5",
            };
            let mut params = vec!["--level".into(), level.into()];
            if cmd == "dense" {
                params.push("--dense".into())
            }
            params.extend([src.clone(), dst.clone()]);
            create(&params, password, true)?
        }
        [cmd, src] if src == "-" && matches!(cmd.as_str(), "list" | "test") => {
            zyl_rs::read_stream(Box::new(std::io::stdin()), None, cmd == "list", password)?
        }
        [cmd, src, dest] if src == "-" && cmd == "extract" => zyl_rs::read_stream(
            Box::new(std::io::stdin()),
            Some(Path::new(dest)),
            false,
            password,
        )?,
        [cmd, src] if cmd == "check-stream" => zyl_rs::check_stream(Path::new(src), password)?,
        [cmd, src, dst, level, ..]
            if matches!(cmd.as_str(), "repack-zip" | "repack-tar" | "repack-stream") =>
        {
            zyl_rs::jobs::convert(
                Path::new(src),
                Path::new(dst),
                level.parse()?,
                password,
                true,
            )?
        }

        [cmd, src, dir] if cmd == "compare" => {
            zyl_rs::zip_plan::compare(Path::new(src), Path::new(dir), None, password)?
        }
        [cmd, flag, plan, src, dir] if cmd == "compare" && flag == "-plan" => {
            zyl_rs::zip_plan::compare(
                Path::new(src),
                Path::new(dir),
                Some(Path::new(plan)),
                password,
            )?
        }
        [cmd, src, dir, plan, choice, dest] if cmd == "update-zip" => zyl_rs::zip_update::update(
            Path::new(src),
            Path::new(dir),
            Path::new(plan),
            Path::new(choice),
            Path::new(dest),
        )?,
        [cmd, src, dir, dest] if cmd == "add" => {
            zyl_rs::add_members(Path::new(src), Path::new(dir), Path::new(dest), password)?
        }
        [cmd, src, key, file, dest] if cmd == "replace-member" => zyl_rs::replace_member::replace(
            Path::new(src),
            key,
            Path::new(file),
            Path::new(dest),
            password,
        )?,
        [cmd, src, key, file, dest] if cmd == "replace" => {
            zyl_rs::zip_update::replace(Path::new(src), key, Path::new(file), Path::new(dest))?
        }

        [cmd, sep, src, out] if cmd == "sfx-zyl" && sep == "--" => {
            zyl_rs::sfx::create(Path::new(src), Path::new(out), password)?
        }
        [cmd, rest @ ..] if cmd == "hash" => hash(rest)?,
        [cmd, src, dest] if matches!(cmd.as_str(), "compress" | "decompress") => {
            zyl_rs::single(Path::new(src), Path::new(dest), 1, cmd == "compress")?
        }
        [cmd, flag, n, src, dest] if cmd == "compress" && flag == "-level" => {
            zyl_rs::single(Path::new(src), Path::new(dest), n.parse()?, true)?
        }
        [cmd, src] if cmd == "catalog" => zyl_rs::viewer::catalog(Path::new(src), password, None)?,
        [cmd, flag, src]
            if cmd == "catalog" && matches!(flag.as_str(), "-viewer" | "-viewer-dates") =>
        {
            zyl_rs::viewer::catalog(Path::new(src), password, Some(flag == "-viewer-dates"))?
        }

        [cmd, src] if cmd == "encrypted-members" => {
            zyl_rs::viewer::encrypted_members(Path::new(src), password)?
        }
        [cmd, src, out, plan, level] if cmd == "edit-container" => zyl_rs::edit::candidate(
            Path::new(src),
            Path::new(out),
            Path::new(plan),
            level.parse()?,
            password,
        )?,
        [cmd, sep, src, out, plan] if cmd == "edit-zyl" && sep == "--" => {
            let changes: Vec<zyl_rs::edit::Change> =
                serde_json::from_reader(std::fs::File::open(plan)?)?;
            ensure!(!changes.is_empty());
            zyl_rs::edit::apply(Path::new(src), Path::new(out), &changes, password)?
        }
        [cmd, src, out] if matches!(cmd.as_str(), "classic" | "compat") && password.is_none() => {
            zyl_rs::transcode::convert(Path::new(src), Path::new(out), cmd == "compat")?
        }
        [cmd, src, out] if cmd == "classic" => {
            zyl_rs::edit::apply(Path::new(src), Path::new(out), &[], password)?
        }
        [cmd, rest @ ..] if matches!(cmd.as_str(), "create" | "pack") => {
            create(rest, password, cmd == "create")?
        }
        [cmd, src, key] if cmd == "read" => {
            zyl_rs::viewer::read(Path::new(src), key, password, &mut std::io::stdout().lock())?
        }
        [cmd, src, key] if cmd == "cat" => zyl_rs::random::cat_with_password(
            Path::new(src),
            key,
            None,
            &mut std::io::stdout().lock(),
            password,
        )?,
        [cmd, src, key, at, len] if cmd == "cat" => zyl_rs::random::cat_with_password(
            Path::new(src),
            key,
            Some((at.parse()?, len.parse()?)),
            &mut std::io::stdout().lock(),
            password,
        )?,
        [cmd, src, out] if cmd == "protect" => {
            zyl_rs::recovery::protect(Path::new(src), Path::new(out), 2, password)?
        }
        [cmd, flag, n, src, out]
            if cmd == "protect" && matches!(flag.as_str(), "--parity" | "-parity") =>
        {
            zyl_rs::recovery::protect(Path::new(src), Path::new(out), n.parse()?, password)?
        }
        [cmd, src, out]
            if cmd == "repair"
                && Path::new(out)
                    .extension()
                    .is_some_and(|s| s.eq_ignore_ascii_case("zip")) =>
        {
            ensure!(password.is_none(), "encrypted ZIP recovery unavailable");
            let (good, bad) = zyl_rs::zip_repair::recover(Path::new(src), Path::new(out))?;
            println!("RECOVERED {good} SKIPPED {bad}");
        }
        [cmd, src, out] if cmd == "repair" => {
            zyl_rs::recovery::repair(Path::new(src), Path::new(out), password)?
        }
        [cmd] if cmd == "--version" => {
            if let Some(product) = option_env!("ZYL_PRODUCT_VERSION") {
                println!("Zyl {product}")
            } else {
                println!("zyl-rs {}", env!("CARGO_PKG_VERSION"))
            }
        }
        [cmd, flag, src, out]
            if cmd == "extract"
                && matches!(
                    flag.as_str(),
                    "--metadata" | "-metadata" | "--portable-metadata" | "-portable-metadata"
                ) =>
        {
            ensure!(!options.smart && !options.wrap);
            zyl_rs::extract_metadata(
                Path::new(src),
                Path::new(out),
                password,
                !flag.contains("portable"),
            )?
        }
        [cmd, src, out] if cmd == "extract" => zyl_rs::extract_options(
            Path::new(src),
            Some(Path::new(out)),
            false,
            password,
            options.smart,
            options.wrap,
        )?,
        [cmd, src] if matches!(cmd.as_str(), "test" | "list") => {
            zyl_rs::unpack(Path::new(src), None, cmd == "list", password)?
        }
        _ => bail!(
            "pack [-level 0..9] [--solid|--solid64] [--binary] [--ppmd] [-volume SIZE] [-recovery] [-verify] SOURCE OUTPUT | test/list ARCHIVE | extract ARCHIVE NEW_DIRECTORY | cat ARCHIVE PATH [OFFSET LENGTH] | protect ARCHIVE REC | repair ARCHIVE NEW_ARCHIVE"
        ),
    }
    zyl_rs::progress::finish();
    Ok(())
}

fn width(value: &str) -> Result<u64> {
    for (unit, scale) in [("KiB", 1024), ("MiB", 1 << 20), ("GiB", 1 << 30), ("", 1)] {
        if let Some(n) = value.strip_suffix(unit) {
            return n
                .parse::<u64>()?
                .checked_mul(scale)
                .context("volume size overflow");
        }
    }
    bail!("invalid volume size")
}
fn create(args: &[String], password: Option<&[u8]>, session: bool) -> Result<()> {
    let [flags @ .., src, dest] = args else {
        bail!("missing input or output")
    };
    let mut iter = flags.iter();
    let mut level: i32 = 5;
    let mut volume = None;
    let mut parity = None;
    let mut verify = false;
    let mut skip_empty = false;
    let mut dense = false;
    let mut solid = None;
    let mut wide = false;
    let mut ppmd = false;
    let mut binary = false;
    let mut checkpoint = session;
    let mut resume = false;
    while let Some(flag) = iter.next() {
        match flag.as_str() {
            "-level" | "--level" => level = iter.next().context("level")?.parse()?,
            "-volume" | "--volume" => volume = Some(width(iter.next().context("volume")?)?),
            "-parity" | "--parity" => {
                parity = Some(iter.next().context("parity")?.parse::<usize>()?)
            }
            "-recovery" | "--recovery" => {
                parity.get_or_insert(2);
            }
            "-skip-empty-dirs" | "--skip-empty-dirs" => skip_empty = true,
            "-dense" | "--dense" => dense = true,
            "--ppmd" => ppmd = true,
            "-solid" | "--solid" | "-solid=true" | "--solid=true" => solid = Some(true),
            "-solid=false" | "--solid=false" => solid = Some(false),
            "--solid64" => wide = true,
            "-binary" | "--binary" => binary = true,
            "--checkpoint" => checkpoint = true,
            "-resume" | "--resume" => resume = true,
            "-verify" | "--verify" => verify = true,
            _ => bail!("unsupported option {flag}"),
        }
    }
    let src = Path::new(src);
    let target = Path::new(dest);
    let seven = dest.to_ascii_lowercase().ends_with(".7z");
    ensure!(
        !ppmd || (seven && level > 0),
        "PPMd requires a compressed 7z target"
    );
    ensure!(
        !wide
            || (solid != Some(false)
                && (dest == "-" || dest.to_ascii_lowercase().ends_with(".zyl"))),
        "--solid64 requires ZYL"
    );
    let solid = wide || solid.unwrap_or(seven && level == 1);
    if dest.to_ascii_lowercase().ends_with(".cab") {
        ensure!(
            !checkpoint
                && !resume
                && !dense
                && !binary
                && !solid
                && volume.is_none()
                && parity.is_none()
                && password.is_none()
        );
        return zyl_rs::cab::create(src, target, level.try_into()?, skip_empty, verify);
    }
    ensure!(!skip_empty, "skip-empty-dirs requires CAB");
    if checkpoint || resume || (solid && !dest.to_ascii_lowercase().ends_with(".7z")) || binary {
        let opts = zyl_rs::session::Options {
            level,
            dense,
            solid,
            binary,
            parity,
            verify,
            resume,
            volume: volume.unwrap_or(0),
        };
        if dest == "-" {
            use std::io::Write;
            let mut out = std::io::BufWriter::with_capacity(256 << 10, std::io::stdout().lock());
            zyl_rs::session::write_with_dictionary(src, &mut out, opts, password, wide)?;
            out.flush()?;
            return Ok(());
        }
        let reused = zyl_rs::session::create_with_dictionary(src, target, opts, password, wide)?;
        if resume {
            eprintln!("REUSED {reused}");
        }
        return Ok(());
    }
    let rec = format!("{dest}.rec");
    if let Some(k) = parity {
        ensure!(
            (1..=4).contains(&k)
                && target
                    .extension()
                    .is_some_and(|s| s.eq_ignore_ascii_case("zyl"))
                && !Path::new(&rec).try_exists()?,
            "invalid parity, non-ZYL target or existing recovery file"
        );
    }
    let first = format!("{dest}.001");
    let archive = if seven {
        ensure!(
            !dense && !binary && !resume && parity.is_none(),
            "unsupported 7z options"
        );
        zyl_rs::pack_seven_profile(
            src,
            target,
            level,
            password,
            zyl_rs::SevenProfile { solid, ppmd },
            volume,
        )?;
        if volume.is_some() {
            Path::new(&first)
        } else {
            target
        }
    } else if let Some(n) = volume {
        zyl_rs::volumes::pack_options(src, target, level, n, password, dense)?;
        Path::new(&first)
    } else {
        zyl_rs::pack_options(src, target, level, password, dense)?;
        target
    };
    if let Some(k) = parity {
        zyl_rs::recovery::protect(archive, Path::new(&rec), k, password)?
    } else if verify {
        zyl_rs::unpack(archive, None, false, password)?
    }
    Ok(())
}

fn hash(args: &[String]) -> Result<()> {
    use zyl_rs::checksums;
    let (algo, rest) = match args {
        [flag, src] if flag == "-create-manifest" => {
            return checksums::manifest(Path::new(src), None, false);
        }
        [flag, file, src] if matches!(flag.as_str(), "-compare" | "-manifest") => {
            return checksums::manifest(Path::new(src), Some(Path::new(file)), flag == "-manifest");
        }
        [flag, algo, rest @ ..] if flag == "-algo" => (algo.as_str(), rest),
        _ => ("sha256", args),
    };
    ensure!((1..=2).contains(&rest.len()));
    let sum = checksums::hash(Path::new(&rest[0]), algo)?;
    ensure!(
        rest.get(1).is_none_or(|v| v.eq_ignore_ascii_case(&sum)),
        "checksum mismatch"
    );
    println!("{sum}");
    Ok(())
}
