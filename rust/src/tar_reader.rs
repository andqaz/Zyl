//! Последовательный разбор TAR для каталога, предпросмотра и извлечения.
//! Ограничивает расширенные заголовки GNU/PAX и длину потока каждой записи.
//! Обёртки сжатия снимаются до разбора, пути проверяет общий получатель.
use crate::member_meta::MemberMeta;
use anyhow::{Context, Result, bail, ensure};
use std::io::{self, BufRead, BufReader, Read};

const SECTOR: usize = 512;
const MAX_EXTENSION: u64 = 8 << 20;

fn number(field: &[u8]) -> Result<u64> {
    if field[0] == 0x80 {
        return field[1..].iter().try_fold(0u64, |n, &b| {
            n.checked_mul(256)
                .and_then(|n| n.checked_add(b.into()))
                .context("TAR number overflow")
        });
    }
    let s = std::str::from_utf8(field)?.trim_matches([' ', '\0']);
    ensure!(
        !s.is_empty() && s.bytes().all(|b| matches!(b, b'0'..=b'7')),
        "invalid TAR number"
    );
    Ok(u64::from_str_radix(s, 8)?)
}
fn name(bytes: &[u8]) -> Result<&str> {
    Ok(std::str::from_utf8(
        bytes.split(|&b| b == 0).next().unwrap_or_default(),
    )?)
}

#[derive(Default)]
struct Extensions {
    path: Option<String>,
    link: Option<String>,
    nanos: u32,
    size: Option<u64>,
    mtime: Option<u64>,
    pending: bool,
}
impl Extensions {
    fn pax(&mut self, mut data: &[u8], global: bool) -> Result<()> {
        while !data.is_empty() {
            let space = memchr::memchr(b' ', data).context("invalid PAX length")?;
            let n = std::str::from_utf8(&data[..space])?.parse::<usize>()?;
            ensure!(
                n > space + 2 && n <= data.len() && data[n - 1] == b'\n',
                "invalid PAX boundary"
            );
            let pair = &data[space + 1..n - 1];
            let eq = memchr::memchr(b'=', pair).context("invalid PAX field")?;
            let key = &pair[..eq];
            let value = || std::str::from_utf8(&pair[eq + 1..]);
            match key {
                b"path" if !global => self.path = Some(value()?.to_owned()),
                b"size" if !global => self.size = Some(value()?.parse()?),
                b"linkpath" if !global => self.link = Some(value()?.to_owned()),
                b"linkpath" => bail!("global TAR link"),
                b"mtime" => {
                    let (seconds, fraction) = value()?.split_once('.').unwrap_or((value()?, ""));
                    self.mtime = seconds.parse().ok();
                    ensure!(
                        fraction.bytes().all(|b| b.is_ascii_digit()),
                        "invalid TAR fraction"
                    );
                    self.nanos = fraction
                        .bytes()
                        .chain(std::iter::repeat(b'0'))
                        .take(9)
                        .fold(0, |n, d| n * 10 + u32::from(d - b'0'));
                }
                b"path" | b"size" | b"SCHILY.realsize" => bail!("unsupported PAX layout"),
                k if k.starts_with(b"GNU.sparse.") => bail!("unsupported sparse TAR"),
                _ => {}
            }
            data = &data[n..];
        }
        Ok(())
    }
}

/// Вызывает обработчик для каждого файла или каталога. Значение true
/// останавливает обход после выборочного чтения без проверки остатка архива.
pub(crate) fn visit(
    input: impl Read,
    mut entry: impl FnMut(&str, bool, u64, MemberMeta, &mut dyn Read) -> Result<bool>,
) -> Result<bool> {
    let mut reader = BufReader::with_capacity(128 << 10, input);
    let mut block = [0; SECTOR];
    let mut ext = Extensions::default();
    let mut global = Extensions::default();
    let mut seen = false;
    // Жёсткая ссылка может указывать лишь на обычный файл этого архива.
    let mut originals = std::collections::HashSet::new();
    let mut names_left = crate::index::LIMIT;
    loop {
        crate::control::checkpoint()?;
        if reader.fill_buf()?.is_empty() {
            ensure!(seen && !ext.pending, "incomplete TAR");
            return Ok(false);
        }
        reader.read_exact(&mut block)?;
        if block == [0; SECTOR] {
            ensure!(!ext.pending, "missing TAR member");
            loop {
                let bytes = reader.fill_buf()?;
                if bytes.is_empty() {
                    return Ok(false);
                }
                ensure!(bytes.iter().all(|&b| b == 0), "trailing TAR data");
                let n = bytes.len();
                reader.consume(n)
            }
        }
        seen = true;
        let checksum = number(&block[148..156])?;
        block[148..156].fill(b' ');
        ensure!(
            checksum == block.iter().map(|&b| u64::from(b)).sum::<u64>(),
            "invalid TAR checksum"
        );
        let kind = block[156];
        let mut size = number(&block[124..136])?;
        if matches!(kind, b'K' | b'L' | b'x' | b'g') {
            ensure!(size <= MAX_EXTENSION, "TAR extension too large");
            let mut bytes = vec![0; size as usize];
            reader.read_exact(&mut bytes)?;
            ext.pending |= kind != b'g';
            match kind {
                b'K' => ext.link = Some(name(&bytes)?.to_owned()),
                b'L' => ext.path = Some(name(&bytes)?.to_owned()),
                b'g' => global.pax(&bytes, true)?,
                _ => ext.pax(&bytes, false)?,
            }
        } else {
            ensure!(
                matches!(kind, 0 | b'0' | b'1' | b'2' | b'5' | b'7'),
                "unsupported TAR entry"
            );
            let path = if let Some(path) = ext.path.take() {
                path
            } else {
                let leaf = name(&block[..100])?;
                if &block[257..263] == b"ustar\0" && block[345] != 0 {
                    format!("{}/{}", name(&block[345..500])?, leaf)
                } else {
                    leaf.to_owned()
                }
            };
            ensure!(!path.is_empty() && !path.contains('\0'), "invalid TAR path");
            let dir = kind == b'5' || path.ends_with('/');
            size = ext.size.unwrap_or(size);
            ensure!(!dir || size == 0, "nonempty TAR directory");
            let mut meta = MemberMeta::tar(
                ext.mtime
                    .or(global.mtime)
                    .or_else(|| number(&block[136..148]).ok()),
                number(&block[100..108]).ok(),
            );
            let nanos = if ext.mtime.is_some() {
                ext.nanos
            } else {
                global.nanos
            };
            meta.modified = meta
                .modified
                .and_then(|t| t.checked_add(std::time::Duration::from_nanos(nanos.into())));
            if kind == b'1' || kind == b'2' {
                ensure!(!dir && size == 0, "invalid TAR symlink");
                let target = match ext.link.take() {
                    Some(v) => v,
                    None => name(&block[157..257])?.to_owned(),
                };
                let path = path.strip_prefix("./").unwrap_or(&path);
                for segment in path.split('/') {
                    crate::validate(segment)?;
                }
                let target = if kind == b'1' {
                    let t = target.strip_prefix("./").unwrap_or(&target);
                    for segment in t.split('/') {
                        crate::validate(segment)?;
                    }
                    ensure!(originals.contains(t), "missing TAR hard link source");
                    t
                } else {
                    target.as_str()
                };
                ensure!(
                    (1..=4096).contains(&target.len()) && crate::links::safe(path, target),
                    "unsafe TAR link"
                );
                if entry(
                    path,
                    false,
                    target.len() as u64,
                    if kind == b'1' {
                        meta.hardlink()
                    } else {
                        meta.symlink()
                    },
                    &mut target.as_bytes(),
                )? {
                    return Ok(true);
                }
                ext = Extensions::default();
                continue;
            }
            ensure!(ext.link.is_none(), "unexpected TAR linkpath");
            ext = Extensions::default();
            if !dir {
                let file = path.strip_prefix("./").unwrap_or(&path);
                names_left = names_left
                    .checked_sub(file.len() + 48)
                    .context("TAR names limit")?;
                originals.insert(file.to_owned());
            }
            let mut stream = reader.by_ref().take(size);
            if entry(&path, dir, size, meta, &mut stream)? {
                return Ok(true);
            }
            if stream.limit() != 0 {
                io::copy(&mut stream, &mut io::sink())?;
            }
            ensure!(stream.limit() == 0, "truncated TAR entry");
        }
        let padding = (SECTOR - size as usize % SECTOR) % SECTOR;
        reader.read_exact(&mut block[..padding])?;
    }
}
