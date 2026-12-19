//! Объединяет записи соседних томов RAR до декодирования. Имя следующего
//! тома вычисляется только из пути пользователя. Переход по ссылкам запрещён.
use super::native::{self, Index, LIMIT};
use anyhow::{Context, Result, ensure};
use std::{
    collections::HashSet,
    path::{Path, PathBuf},
};

pub(super) struct Piece {
    pub file: usize,
    pub position: u64,
    pub length: usize,
    pub crc: Option<u32>,
    pub digest: Option<[u8; 32]>,
}

// В старой нумерации за .rar следуют .r00 … .r99, .s00 и так далее.
// Сохраняем регистр расширения и не меняем родительскую папку.
fn next(path: &Path, index: usize, classic: bool) -> Option<PathBuf> {
    let stem = path.file_stem()?.to_str()?;
    let ext = path.extension()?.to_str()?;
    if classic
        && ext.eq_ignore_ascii_case("rar")
        && !stem.rsplit_once('.').is_some_and(|(_, suffix)| {
            suffix
                .get(..4)
                .is_some_and(|v| v.eq_ignore_ascii_case("part"))
                && suffix[4..].parse::<usize>() == Ok(1)
        })
    {
        let n = index.checked_sub(1)?;
        if n >= 900 {
            return None;
        }
        let first = if ext == "RAR" { b'R' } else { b'r' };
        let letter = (first + (n / 100) as u8) as char;
        return Some(path.with_extension(format!("{letter}{:02}", n % 100)));
    }
    let (prefix, number) = stem.rsplit_once('.')?;
    if !number.get(..4)?.eq_ignore_ascii_case("part") {
        return None;
    }
    let digits = number.get(4..)?;
    if !digits.bytes().all(|v| v.is_ascii_digit()) || digits.parse::<usize>().ok()? != 1 {
        return None;
    }
    let file = format!(
        "{prefix}.{}{:0width$}.{ext}",
        &number[..4],
        index + 1,
        width = digits.len()
    );
    Some(path.with_file_name(file))
}
pub(super) fn open(path: &Path, password: Option<&[u8]>) -> Result<Option<Index>> {
    let Some((mut archive, mut rows, mut details)) = native::part(path, password, 0)? else {
        return Ok(None);
    };
    // Для крупной записи Store с общей историей нужно сохранить хвост
    // словаря. Передаём такой архив целиком совместимому читателю до записи.
    let mut solid = false;
    for (entry, row) in archive.entries.iter().zip(&rows).rev() {
        if row.directory {
            continue;
        }
        if entry.stored
            && (entry.packed as u64 > LIMIT || row.size > LIMIT)
            && (solid || entry.solid)
        {
            return Ok(None);
        }
        solid = entry.solid;
    }
    let split = archive.entries.iter().any(|e| e.split != 0);
    if !archive.more && !split {
        return Ok(Some((archive, rows, details)));
    }
    ensure!(
        archive.entries.first().is_none_or(|e| e.split & 1 == 0),
        "open first RAR volume"
    );
    if next(path, 1, archive.classic).is_none() {
        return Ok(None);
    }
    let mut names: HashSet<_> = rows.iter().map(|r| r.name.clone()).collect();
    let mut bytes: usize = names.iter().map(String::len).sum();
    let mut total: u64 = rows.iter().map(|r| r.size).sum();
    while archive.more {
        let index = archive.files.len();
        ensure!(index < 512, "too many RAR volumes");
        let p = next(path, index, archive.classic).context("invalid RAR volume number")?;
        ensure!(p.parent() == path.parent() && p != path);
        let Some((part, items, metadata)) = native::part(&p, password, index)? else {
            return Ok(None);
        };
        if part.classic != archive.classic {
            return Ok(None);
        }
        archive.more = part.more;
        archive.files.extend(part.files);
        ensure!(!items.is_empty(), "empty RAR volume");
        for ((entry, item), detail) in part.entries.into_iter().zip(items).zip(metadata) {
            let pending = archive.entries.last().is_some_and(|e| e.split & 2 != 0);
            ensure!(pending == (entry.split & 1 != 0), "mismatched RAR volume");
            if pending {
                let previous = rows.last().context("missing RAR entry")?;
                let head = archive.entries.last_mut().context("missing RAR span")?;
                ensure!(
                    previous.name == item.name
                        && previous.size == item.size
                        && !item.directory
                        && head.version == entry.version
                        && head.old_password == entry.old_password
                        && head.stored == entry.stored
                        && head.salt == entry.salt
                        && head.window == entry.window,
                    "inconsistent RAR continuation"
                );
                let packed = head
                    .packed
                    .checked_add(entry.packed)
                    .context("RAR length overflow")?;
                if archive.classic
                    && packed > LIMIT as usize
                    && head.version != 29
                    && (!head.stored || head.old_password || head.version == 13)
                {
                    return Ok(None);
                }
                ensure!(
                    match (&head.crypt, &entry.crypt) {
                        (None, None) => true,
                        (Some(first), Some(next)) => first.same_stream(next),
                        _ => false,
                    },
                    "RAR encryption changed across volumes"
                );
                head.crypt = entry.crypt;
                head.digest = entry.digest;
                head.packed = packed;
                head.pieces.extend(entry.pieces);
                head.crc = entry.crc;
                head.split = entry.split & 2;
            } else {
                total = total
                    .checked_add(item.size)
                    .context("RAR length overflow")?;
                bytes += item.name.len();
                ensure!(
                    total <= 1 << 44
                        && bytes <= 128 << 20
                        && rows.len() < 1_000_000
                        && names.insert(item.name.clone()),
                    "invalid RAR volume index"
                );
                archive.entries.push(entry);
                rows.push(item);
                details.push(detail)
            }
        }
    }
    ensure!(
        archive.entries.iter().all(|e| e.split == 0),
        "incomplete RAR entry"
    );
    Ok(Some((archive, rows, details)))
}
