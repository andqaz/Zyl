//! Потоковое чтение ISO 9660 и Joliet из ISO, IMG и несжатых UDIF.
//! Проверяет границы секторов, циклы каталогов и продолжения больших файлов.
use crate::{containers::Sink, viewer::Row};
use anyhow::{Context, Result, ensure};
use byteorder::{BigEndian as Be, ByteOrder, LittleEndian as Le};
use sha1::{Digest, Sha1};
use std::{
    collections::HashSet,
    fs::File,
    io::{self, Read, Seek, SeekFrom, Write},
    path::Path,
};

const BLOCK: usize = 2048;
const LIMIT: usize = 128 << 20;
pub(super) struct Item {
    pub(super) row: Row,
    pub(super) meta: crate::member_meta::MemberMeta,
    pub(super) checksum: Option<[u8; 20]>,
    pub(super) parts: Vec<(u64, u64)>,
}
pub(crate) struct Image {
    pub(super) file: File,
    pub(super) items: Vec<Item>,
}

fn number(bytes: &[u8]) -> Result<u64> {
    let value = Le::read_u32(bytes);
    ensure!(
        value == Be::read_u32(&bytes[4..]),
        "inconsistent ISO number"
    );
    Ok(value.into())
}
// ISO 9660 хранит местное время и смещение в четвертях часа.
// Некоторые авторы оставляют дату пустой, что не мешает чтению данных.
fn recording_time(record: &[u8]) -> Option<std::time::SystemTime> {
    let quarters = record[24] as i8;
    if !(-48..=52).contains(&quarters) {
        return None;
    }
    let day = time::Date::from_calendar_date(
        1900 + i32::from(record[18]),
        record[19].try_into().ok()?,
        record[20],
    )
    .ok()?;
    let offset = time::UtcOffset::from_whole_seconds(i32::from(quarters) * 900).ok()?;
    Some(
        day.with_hms(record[21], record[22], record[23])
            .ok()?
            .assume_offset(offset)
            .into(),
    )
}
fn extent(record: &[u8], limit: u64) -> Result<(u64, u64)> {
    ensure!(
        record.len() >= 34 && record[1] == 0 && record[26..28] == [0, 0],
        "unsupported ISO layout"
    );
    let start = number(&record[2..])? * BLOCK as u64;
    let length = number(&record[10..])?;
    ensure!(start + length <= limit, "invalid ISO extent");
    Ok((start, length))
}
fn id(raw: &[u8], unicode: bool) -> Result<String> {
    let mut name = if unicode {
        ensure!(raw.len().is_multiple_of(2));
        char::decode_utf16(
            raw.as_chunks::<2>()
                .0
                .iter()
                .copied()
                .map(u16::from_be_bytes),
        )
        .collect::<Result<String, _>>()?
    } else {
        std::str::from_utf8(raw)?.to_owned()
    };
    if name.ends_with(";1") {
        name.truncate(name.len() - 2);
        if !unicode && name.ends_with('.') {
            name.pop();
        }
    }
    crate::validate(&name)?;
    Ok(name)
}

impl Image {
    /// Читает только дескрипторы тома и каталоги. Другие файловые системы
    /// не интерпретируются как ISO по одному лишь расширению.
    pub(crate) fn open(path: &Path) -> Result<Option<Self>> {
        let mut file = File::open(path)?;
        let mut length = file.metadata()?.len();
        if length >= 512
            && path
                .extension()
                .is_some_and(|x| x.eq_ignore_ascii_case("img"))
            && let Some(image) = super::fat::open(file.try_clone()?)?
        {
            return Ok(Some(image));
        }
        if length < 17 * BLOCK as u64 {
            return Ok(None);
        }
        if path
            .extension()
            .is_some_and(|s| s.eq_ignore_ascii_case("dmg"))
        {
            let mut tail = [0; 512];
            file.seek(SeekFrom::End(-512))?;
            file.read_exact(&mut tail)?;
            if &tail[..4] != b"koly" || Be::read_u64(&tail[24..]) != 0 {
                return Ok(None);
            }
            let size = Be::read_u64(&tail[32..]);
            ensure!(size <= length - 512);
            length = size;
        }
        let mut block = [0; BLOCK];
        file.seek(SeekFrom::Start(16 * BLOCK as u64))?;
        let mut root = None;
        let mut unicode = false;
        for _ in 0..64 {
            file.read_exact(&mut block)?;
            if &block[1..7] != b"CD001\x01" {
                return Ok(None);
            }
            if block[0] == 255 {
                break;
            }
            let joliet = block[0] == 2 && matches!(&block[88..91], b"%/@" | b"%/C" | b"%/E");
            if (block[0] == 1 && root.is_none()) || joliet {
                if Le::read_u16(&block[128..]) != BLOCK as u16 {
                    return Ok(None);
                }
                ensure!(
                    number(&block[80..])? * BLOCK as u64 <= length,
                    "truncated image"
                );
                root = Some(extent(&block[156..190], length)?);
                unicode = joliet;
            }
        }
        let Some(root) = root else { return Ok(None) };
        let mut stack = vec![(String::new(), root)];
        let mut dirs = HashSet::new();
        let mut seen = HashSet::new();
        let mut items: Vec<Item> = Vec::new();
        let mut budget = LIMIT;
        while let Some((parent, (at, size))) = stack.pop() {
            ensure!(
                dirs.insert(at) && size != 0 && size <= LIMIT as u64,
                "cyclic or oversized ISO directory"
            );
            file.seek(SeekFrom::Start(at))?;
            let mut continuation = false;
            for sector in 0..size.div_ceil(BLOCK as u64) {
                crate::control::checkpoint()?;
                let n = (size - sector * BLOCK as u64).min(BLOCK as u64) as usize;
                file.read_exact(&mut block[..n])?;
                let mut data = &block[..n];
                while let Some(&len) = data.first().filter(|b| **b != 0) {
                    let record = data.get(..len as usize).context("split ISO record")?;
                    data = &data[len as usize..];
                    let part = extent(record, length)?;
                    let raw = record
                        .get(33..33 + usize::from(record[32]))
                        .context("invalid ISO name")?;
                    if !unicode && record.get(34..36) == Some(b"SP") {
                        return Ok(None);
                    }
                    if raw == [0] || raw == [1] {
                        continue;
                    }
                    let leaf = id(raw, unicode)?;
                    let name = if parent.is_empty() {
                        leaf
                    } else {
                        format!("{parent}/{leaf}")
                    };
                    ensure!(name.len() <= 65535 && name.split('/').count() <= 512);
                    budget = budget
                        .checked_sub(name.len() + 128)
                        .context("ISO catalog limit")?;
                    let directory = record[25] & 2 != 0;
                    if continuation {
                        let item = items.last_mut().context("missing ISO part")?;
                        ensure!(item.row.name == name && !directory);
                        item.row.size += part.1;
                        item.parts.push(part);
                    } else {
                        ensure!(seen.insert(name.clone()), "duplicate ISO path");
                        if directory {
                            stack.push((name.clone(), part))
                        }
                        let day = (1900 + u32::from(record[18])) * 10000
                            + 100 * u32::from(record[19])
                            + u32::from(record[20]);
                        items.push(Item {
                            row: Row {
                                name,
                                size: if directory { 0 } else { part.1 },
                                directory,
                                encrypted: false,
                                day,
                            },
                            parts: vec![part],
                            meta: crate::member_meta::MemberMeta {
                                modified: recording_time(record),
                                mode: None,
                            },
                            checksum: None,
                        });
                    }
                    continuation = record[25] & 128 != 0;
                    ensure!(!continuation || !directory);
                }
            }
            ensure!(!continuation, "incomplete ISO member");
        }
        Ok(Some(Self { file, items }))
    }
    pub(crate) fn rows(self) -> Vec<Row> {
        self.items.into_iter().map(|item| item.row).collect()
    }
    pub(crate) fn visit(
        mut self,
        sink: &mut Sink,
        selected: Option<(&str, &mut dyn Write)>,
    ) -> Result<()> {
        for item in self.items {
            let row = item.row;
            if selected
                .as_ref()
                .is_some_and(|(key, _)| row.directory || *key != row.name)
            {
                continue;
            }
            let mut stream = Parts {
                file: &mut self.file,
                parts: item.parts.into_iter(),
                remaining: 0,
                #[cfg(unix)]
                offset: 0,
                check: item.checksum.map(|hash| (Sha1::new(), hash)),
            };
            if let Some((_, out)) = selected {
                ensure!(io::copy(&mut stream, out)? == row.size);
                return Ok(());
            }
            if row.directory {
                sink.entry(&row.name, true, 0, item.meta, &mut io::empty())?
            } else {
                sink.entry(&row.name, false, row.size, item.meta, &mut stream)?
            }
        }
        ensure!(selected.is_none(), "missing image member");
        Ok(())
    }
}
struct Parts<'a> {
    file: &'a mut File,
    parts: std::vec::IntoIter<(u64, u64)>,
    remaining: u64,
    #[cfg(unix)]
    offset: u64,
    check: Option<(Sha1, [u8; 20])>,
}
impl Read for Parts<'_> {
    fn read(&mut self, dst: &mut [u8]) -> io::Result<usize> {
        while self.remaining == 0 {
            let Some((start, size)) = self.parts.next() else {
                if let Some((digest, expected)) = self.check.take()
                    && digest.finalize()[..] != expected
                {
                    return Err(io::Error::new(
                        io::ErrorKind::InvalidData,
                        "WIM data checksum",
                    ));
                }
                return Ok(0);
            };
            #[cfg(unix)]
            {
                self.offset = start;
            }
            #[cfg(not(unix))]
            self.file.seek(SeekFrom::Start(start))?;
            self.remaining = size;
        }
        #[cfg(unix)]
        let n = {
            use std::os::unix::fs::FileExt;
            let len = dst.len().min(self.remaining as usize);
            let n = self.file.read_at(&mut dst[..len], self.offset)?;
            self.offset += n as u64;
            n
        };
        #[cfg(not(unix))]
        let n = (&mut *self.file).take(self.remaining).read(dst)?;
        if n == 0 && !dst.is_empty() {
            return Err(io::ErrorKind::UnexpectedEof.into());
        }
        if let Some((hash, _)) = &mut self.check {
            hash.update(&dst[..n]);
        }
        self.remaining -= n as u64;
        Ok(n)
    }
}
