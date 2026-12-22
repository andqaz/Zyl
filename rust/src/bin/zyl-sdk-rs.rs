// SPDX-License-Identifier: MIT
//! JSON-транспорт для синхронных и асинхронных SDK. Секреты читаются только из stdin.
use anyhow::{Result, bail, ensure};
use serde::Deserialize;
use std::{
    io::{self, Read, Write},
    path::PathBuf,
};
use zeroize::Zeroizing;
#[derive(Deserialize, Default)]
#[serde(default, deny_unknown_fields, rename_all = "camelCase")]
struct Options {
    #[serde(alias = "Level")]
    level: Option<i32>,
    #[serde(alias = "Dense")]
    dense: bool,
    #[serde(alias = "Solid")]
    solid: bool,
    #[serde(alias = "Solid64")]
    solid64: bool,
    #[serde(alias = "Binary")]
    binary: bool,
    #[serde(alias = "VolumeBytes")]
    volume_bytes: u64,
    #[serde(alias = "Recovery")]
    recovery: bool,
    #[serde(alias = "Resume")]
    resume: bool,
    #[serde(alias = "Verify")]
    verify: bool,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Request {
    #[serde(alias = "Operation")]
    operation: String,
    #[serde(alias = "Archive")]
    archive: PathBuf,
    #[serde(alias = "Password")]
    password: Option<String>,
    #[serde(alias = "Target")]
    target: Option<PathBuf>,
    #[serde(alias = "Source")]
    source: Option<PathBuf>,
    #[serde(alias = "Member")]
    member: Option<String>,
    #[serde(alias = "Offset")]
    offset: Option<u64>,
    #[serde(alias = "Length")]
    length: Option<u64>,
    #[serde(alias = "Parity")]
    parity: Option<usize>,
    #[serde(default)]
    #[serde(alias = "Options")]
    options: Option<Options>,
    #[serde(default)]
    #[serde(alias = "Names")]
    names: Option<Vec<String>>,
    #[serde(default)]
    #[serde(alias = "Changes")]
    changes: Option<Vec<zyl_rs::edit::Change>>,
}
// Ошибки чтения архива отделяем от ошибок транспорта. Не меняем коды
// файловой системы, например отсутствие тома или запрет доступа.
fn decoded<T>(value: Result<T>) -> Result<T> {
    value.map_err(|e| {
        if e.downcast_ref::<io::Error>().is_some() || e.to_string().contains("invalid password") {
            e
        } else {
            io::Error::new(io::ErrorKind::InvalidData, e.to_string()).into()
        }
    })
}
fn execute(mut q: Request) -> Result<()> {
    let secret = q.password.take().map(Zeroizing::new);
    let pw = secret.as_ref().map(|p| p.as_bytes());
    if let Some(p) = pw {
        ensure!(
            (1..=4096).contains(&p.len()) && !p.iter().any(|b| matches!(b, 0 | 10 | 13)),
            io::Error::from(io::ErrorKind::InvalidInput)
        )
    }
    let path = &q.archive;
    ensure!(
        !path.as_os_str().is_empty(),
        io::Error::from(io::ErrorKind::InvalidInput)
    );
    if pw.is_none() && matches!(q.operation.as_str(), "verify" | "list" | "read" | "extract") {
        let mut magic = [0; 8];
        if let Ok(mut file) = std::fs::File::open(path)
            && file.read_exact(&mut magic).is_ok()
            && &magic == b"ZYL\x1aE\x01\r\n"
        {
            bail!("invalid password or damaged archive");
        }
    }
    let target = || -> Result<&std::path::Path> {
        let dest = q
            .target
            .as_deref()
            .filter(|p| !p.as_os_str().is_empty())
            .ok_or(io::Error::from(io::ErrorKind::InvalidInput))?;
        ensure!(
            !dest.try_exists()?,
            io::Error::from(io::ErrorKind::AlreadyExists)
        );
        Ok(dest)
    };
    let mut out = io::stdout().lock();
    match q.operation.as_str() {
        "edit" => {
            let changes = q.changes.as_deref().unwrap_or_default();
            ensure!(
                !changes.is_empty(),
                io::Error::from(io::ErrorKind::InvalidInput)
            );
            zyl_rs::edit::apply(path, target()?, changes, pw)?
        }
        "classic" => zyl_rs::sdk::Archive::open(path).classic(target()?)?,
        "create" => {
            let o = q.options.unwrap_or_default();
            let src = q
                .source
                .filter(|s| !s.as_os_str().is_empty())
                .ok_or(io::Error::from(io::ErrorKind::InvalidInput))?;
            ensure!(
                (0..=9).contains(&o.level.unwrap_or(5)),
                io::Error::from(io::ErrorKind::InvalidInput)
            );
            if !o.resume && path.try_exists()? {
                bail!(io::Error::from(io::ErrorKind::AlreadyExists))
            }
            zyl_rs::session::create_with_dictionary(
                &src,
                path,
                zyl_rs::session::Options {
                    level: o.level.unwrap_or(5),
                    dense: o.dense,
                    solid: o.solid || o.solid64,
                    binary: o.binary,
                    volume: o.volume_bytes,
                    parity: q.parity.or(o.recovery.then_some(2)),
                    verify: o.verify,
                    resume: o.resume,
                },
                pw,
                o.solid64,
            )?;
        }
        "verify" => decoded(zyl_rs::unpack(path, None, false, pw))?,
        "extract" => {
            zyl_rs::catalog::extract(path, target()?, q.names.as_deref().unwrap_or_default(), pw)?
        }
        "list" => serde_json::to_writer(&mut out, &decoded(zyl_rs::catalog::list(path, pw))?)?,
        "read" => {
            let len = q.length.unwrap_or_default();
            ensure!(
                len <= 64 << 20 && q.offset.unwrap_or(0).checked_add(len).is_some(),
                io::Error::from(io::ErrorKind::InvalidInput)
            );
            let mut bytes = Zeroizing::new(Vec::new());
            zyl_rs::random::cat_with_password(
                path,
                &q.member
                    .filter(|m| !m.is_empty())
                    .ok_or(io::Error::from(io::ErrorKind::InvalidInput))?,
                Some((q.offset.unwrap_or(0), len)),
                &mut *bytes,
                pw,
            )?;
            out.write_all(&bytes)?
        }
        "protect" => {
            let parity = q.parity.unwrap_or(2);
            ensure!(
                (1..=4).contains(&parity),
                io::Error::from(io::ErrorKind::InvalidInput)
            );
            zyl_rs::recovery::protect(path, target()?, parity, pw)?
        }
        "convert" => {
            let level = q.options.unwrap_or_default().level.unwrap_or(5);
            let archive = zyl_rs::sdk::Archive::open(path);
            let archive = match secret.as_ref() {
                Some(p) => archive.with_password(p.as_str())?,
                None => archive,
            };
            archive.convert(target()?, level)?
        }
        "repair" => zyl_rs::recovery::repair(path, target()?, pw)?,
        _ => bail!(io::Error::from(io::ErrorKind::InvalidInput)),
    }
    Ok(())
}
fn serve() -> Result<()> {
    if zyl_rs::workspace::initialize()? {
        return Ok(());
    }
    const LIMIT: u64 = 8 << 20;
    let mut input = Zeroizing::new(Vec::new());
    io::stdin().lock().take(LIMIT + 1).read_to_end(&mut input)?;
    ensure!(
        input.len() as u64 <= LIMIT,
        io::Error::from(io::ErrorKind::InvalidInput)
    );
    let request = serde_json::from_slice(&input)
        .map_err(|_| io::Error::new(io::ErrorKind::InvalidInput, "invalid request"))?;
    execute(request)
}
fn main() {
    if let Err(e) = serve() {
        let code = if e.to_string().contains("invalid password") {
            "authentication"
        } else {
            match e.downcast_ref::<io::Error>().map(io::Error::kind) {
                Some(io::ErrorKind::AlreadyExists) => "exists",
                Some(io::ErrorKind::NotFound) => "not_found",
                Some(io::ErrorKind::PermissionDenied) => "permission",
                Some(io::ErrorKind::InvalidInput) => "invalid",
                Some(io::ErrorKind::InvalidData | io::ErrorKind::UnexpectedEof) => "corrupt",
                _ => "archive",
            }
        };
        eprintln!("{code}: {e}");
        std::process::exit(1)
    }
}
