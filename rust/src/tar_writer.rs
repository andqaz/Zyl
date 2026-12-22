//! Потоковая запись USTAR для упаковки и конвертации. Длинные пути
//! передаются в расширении PAX, полезные данные ограничены размером записи.
use crate::member_meta::MemberMeta;
use anyhow::{Result, ensure};
use std::{
    io::{self, Read, Write},
    time::UNIX_EPOCH,
};

const SECTOR: usize = 512;
const ZERO: [u8; SECTOR] = [0; SECTOR];

/// Записывает восьмеричное поле или двоичное число GNU для больших файлов.
fn number(field: &mut [u8], mut value: u64) {
    let n = field.len();
    if value >= 1u64 << (3 * (n - 1)) {
        field[0] = 0x80;
        field[n - 8..].copy_from_slice(&value.to_be_bytes());
        return;
    }
    for digit in field[..n - 1].iter_mut().rev() {
        *digit = b'0' + (value & 7) as u8;
        value >>= 3
    }
}
fn header(
    out: &mut impl Write,
    name: &str,
    kind: u8,
    size: u64,
    meta: MemberMeta,
    link: &str,
) -> Result<()> {
    let mut block = ZERO;
    block[..name.len()].copy_from_slice(name.as_bytes());
    number(
        &mut block[100..108],
        u64::from(
            meta.mode
                .unwrap_or(if kind == b'5' { 0o755 } else { 0o644 })
                & 0o777,
        ),
    );
    number(&mut block[108..116], 0);
    number(&mut block[116..124], 0);
    number(&mut block[124..136], size);
    let modified = meta
        .modified
        .and_then(|t| t.duration_since(UNIX_EPOCH).ok())
        .map_or(0, |t| t.as_secs());
    number(&mut block[136..148], modified);
    block[148..156].fill(b' ');
    block[156] = kind;
    ensure!(link.len() <= 100);
    block[157..157 + link.len()].copy_from_slice(link.as_bytes());
    block[257..265].copy_from_slice(b"ustar\x0000");
    let sum = block.iter().map(|&v| v as u64).sum();
    block[154] = 0;
    number(&mut block[148..155], sum);
    out.write_all(&block)?;
    Ok(())
}
fn pad(out: &mut impl Write, size: u64) -> io::Result<()> {
    out.write_all(&ZERO[..(size.wrapping_neg() as usize) & (SECTOR - 1)])
}
/// Проверяет имя и длину записи до перехода к следующему заголовку.
pub(crate) fn append(
    mut out: &mut dyn Write,
    name: &str,
    dir: bool,
    size: u64,
    meta: MemberMeta,
    source: &mut dyn Read,
) -> Result<()> {
    ensure!(
        !name.is_empty() && !name.contains('\0') && name.len() <= 1 << 20 && (!dir || size == 0),
        "invalid TAR member"
    );
    let mut link = String::new();
    if meta.is_link() || meta.is_hardlink() {
        ensure!(!dir && size <= 4096);
        source.read_to_string(&mut link)?;
        ensure!(link.len() as u64 == size && crate::links::safe(name, &link));
    }
    let mut pax = Vec::new();
    let mut record = |key: &str, value: &str| -> Result<()> {
        let suffix = format!(" {key}={value}\n");
        let mut len = suffix.len() + 1;
        while len != suffix.len() + len.ilog10() as usize + 1 {
            len = suffix.len() + len.ilog10() as usize + 1
        }
        write!(pax, "{len}{suffix}")?;
        Ok(())
    };
    let field = if name.len() > 100 {
        record("path", name)?;
        "PaxFile"
    } else {
        name
    };
    if link.len() > 100 {
        record("linkpath", &link)?;
        link.clear();
    }
    if let Some(t) = meta
        .modified
        .and_then(|v| v.duration_since(UNIX_EPOCH).ok())
        && t.subsec_nanos() != 0
    {
        record("mtime", &format!("{}.{:09}", t.as_secs(), t.subsec_nanos()))?;
    }
    if !pax.is_empty() {
        header(
            &mut out,
            "PaxHeader",
            b'x',
            pax.len() as u64,
            MemberMeta::default(),
            "",
        )?;
        out.write_all(&pax)?;
        pad(&mut out, pax.len() as u64)?;
    }
    if meta.is_link() || meta.is_hardlink() {
        return header(
            &mut out,
            field,
            if meta.is_hardlink() { b'1' } else { b'2' },
            0,
            meta,
            &link,
        );
    }
    header(
        &mut out,
        field,
        if dir { b'5' } else { b'0' },
        size,
        meta,
        "",
    )?;
    ensure!(
        io::copy(&mut source.take(size), &mut out)? == size,
        "short TAR input"
    );
    pad(&mut out, size)?;
    Ok(())
}
/// Завершает архив двумя пустыми секторами без закрытия внешнего кодека.
pub(crate) fn finish(out: &mut dyn Write) -> io::Result<()> {
    out.write_all(&[0; SECTOR * 2])
}
