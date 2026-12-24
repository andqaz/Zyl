//! Индекс томов RAR и выдача записей через общий приёмник. Проверяет CRC
//! и BLAKE2sp до публикации результата. Большие Store читаются потоком.
use super::{MemberMeta, Row, lz::Decoder};
use anyhow::{Context, Result, ensure};
use std::{
    collections::HashSet,
    fs::File,
    io::{Read, Seek, SeekFrom, Write},
    path::Path,
    time::{Duration, UNIX_EPOCH},
};
use time::OffsetDateTime;

pub(super) const LIMIT: u64 = 32 << 20;
pub(super) struct Entry {
    pub(super) version: u8,
    pub(super) old_password: bool,
    pub(super) digest: Option<[u8; 32]>,
    pub(super) salt: Option<[u8; 8]>,
    pub(super) link: Option<(u8, Vec<u8>)>,
    pub(super) crypt: Option<super::protected::Record>,
    pub(super) pieces: Vec<super::parts::Piece>,
    pub(super) split: u8,
    pub(super) packed: usize,
    pub(super) window: usize,
    pub(super) solid: bool,
    pub(super) stored: bool,
    pub(super) crc: Option<u32>,
}
pub(super) struct Archive {
    pub(super) password: Option<zeroize::Zeroizing<Vec<u8>>>,
    pub(super) classic: bool,
    pub(super) files: Vec<File>,
    pub(super) more: bool,
    pub(super) entries: Vec<Entry>,
}
pub(super) fn take<'a>(b: &mut &'a [u8], n: usize) -> Result<&'a [u8]> {
    let (v, tail) = b.split_at_checked(n).context("short RAR header")?;
    *b = tail;
    Ok(v)
}
pub(super) fn number(b: &mut &[u8]) -> Result<u64> {
    let mut value = 0;
    for i in 0..10 {
        let v = take(b, 1)?[0];
        ensure!(i != 9 || v < 2, "RAR integer overflow");
        value |= ((v & 127) as u64) << (7 * i);
        if v < 128 {
            return Ok(value);
        }
    }
    anyhow::bail!("RAR integer overflow")
}
fn word(b: &mut &[u8]) -> Result<u32> {
    Ok(u32::from_le_bytes(take(b, 4)?.try_into()?))
}
fn header(file: &mut impl Read) -> Result<Vec<u8>> {
    let mut sum = [0; 4];
    file.read_exact(&mut sum)?;
    let mut bytes = Vec::new();
    loop {
        let mut v = [0];
        file.read_exact(&mut v)?;
        bytes.push(v[0]);
        ensure!(bytes.len() <= 3);
        if v[0] < 128 {
            break;
        }
    }
    let n = number(&mut bytes.as_slice())? as usize;
    let prefix = bytes.len();
    bytes.resize(prefix + n, 0);
    file.read_exact(&mut bytes[prefix..])?;
    ensure!(
        u32::from_le_bytes(sum) == zyl_codecs::crc32::hash(&bytes),
        "RAR header checksum"
    );
    bytes.drain(..prefix);
    Ok(bytes)
}
pub(super) type Index = (Archive, Vec<Row>, Vec<(Vec<u8>, MemberMeta)>);
pub(super) fn part(path: &Path, password: Option<&[u8]>, index: usize) -> Result<Option<Index>> {
    ensure!(path.symlink_metadata()?.is_file());
    let mut file = File::open(path)?;
    let len = file.metadata()?.len();
    let mut sig = [0; 8];
    file.read_exact(&mut sig)?;
    if &sig[..4] == b"RE~^" {
        return super::rar13::index(file, index, sig, password);
    }
    if &sig[..7] == b"Rar!\x1a\x07\x00" {
        return super::classic::index(file, index, password);
    }
    if &sig != b"Rar!\x1a\x07\x01\x00" {
        return Ok(None);
    }
    let mut entries = vec![];
    let mut rows = vec![];
    let mut meta = vec![];
    let mut names = HashSet::new();
    let mut main = false;
    let more;
    let mut total = 0;
    let mut budget = 128 << 20;
    let mut encryption: Option<super::protected::Keys> = None;
    loop {
        let h = if let Some(keys) = &encryption {
            header(&mut keys.header(&mut file)?.as_slice())?
        } else {
            header(&mut file)?
        };
        ensure!(h.len() <= budget);
        budget -= h.len();
        let mut b = h.as_slice();
        let kind = number(&mut b)?;
        let flags = number(&mut b)?;
        if flags & !0x07 != 0 && !(kind == 3 && flags & !0x47 == 0 || kind == 2 && flags & !31 == 0)
        {
            return Ok(None);
        }
        let extra = if flags & 1 != 0 { number(&mut b)? } else { 0 };
        let packed = if flags & 2 != 0 { number(&mut b)? } else { 0 };
        ensure!(extra <= b.len() as u64);
        let mut extras = &b[b.len() - extra as usize..];
        b = &b[..b.len() - extra as usize];
        let offset = file.stream_position()?;
        ensure!(
            offset <= len && packed <= len - offset,
            "truncated RAR data"
        );
        match kind {
            4 if encryption.is_none() && !main && packed == 0 => {
                encryption = Some(super::protected::Record::parse(b, false)?.keys(password)?);
                continue;
            }
            1 => {
                ensure!(!main && packed == 0);
                main = true;
                let features = number(&mut b)?;
                let current = if features & 2 != 0 {
                    number(&mut b)?
                } else {
                    0
                };
                ensure!(
                    index as u64 == current && (index == 0 || features & 1 != 0),
                    "unexpected RAR5 volume number"
                );
                continue;
            }
            5 => {
                ensure!(main && packed == 0);
                let end = if b.is_empty() { 0 } else { number(&mut b)? };
                ensure!(end <= 1);
                more = end == 1;
                break;
            }
            3 if main => {
                if flags & 4 == 0 {
                    // Комментарий, индекс и данные восстановления не входят в дерево.
                    // Не пропускаем неизвестные обязательные записи.
                    let attrs = number(&mut b)?;
                    number(&mut b)?;
                    number(&mut b)?;
                    if attrs & 2 != 0 {
                        word(&mut b)?;
                    }
                    if attrs & 4 != 0 {
                        word(&mut b)?;
                    }
                    number(&mut b)?;
                    number(&mut b)?;
                    let n = number(&mut b)? as usize;
                    if !matches!(take(&mut b, n)?, b"CMT" | b"QO" | b"RR") {
                        return Ok(None);
                    }
                }
                // Пропускаем необязательные сервисные записи (в частности Quick Open).
                file.seek(SeekFrom::Start(offset + packed))?;
                continue;
            }
            2 => ensure!(main),
            _ => return Ok(None),
        }
        let attributes = number(&mut b)?;
        if attributes & !7 != 0 {
            return Ok(None);
        }
        let size = number(&mut b)?;
        let attr = number(&mut b)?;
        let mut time = if attributes & 2 != 0 {
            Some(word(&mut b)?)
        } else {
            None
        };
        let crc = if attributes & 4 != 0 {
            Some(word(&mut b)?)
        } else {
            None
        };
        let method = number(&mut b)?;
        let host = number(&mut b)?;
        let dir = attributes & 1 != 0;
        // Метод Store не использует таблицы и параметры словаря кодека.
        if (method & 0x380 != 0 && method & 0x3f != 0) || method >> 14 != 0 || host > 1 {
            return Ok(None);
        }
        let window = 131072u64 << ((method >> 10) & 15);
        // У короткой несолидной записи история ограничена её длиной,
        // даже если архив создан с большим словарём.
        if method & 0x380 != 0 && window > 128 << 20 && (size > LIMIT || method & 0x40 != 0) {
            return Ok(None);
        }
        let n = number(&mut b)?;
        ensure!(n <= 65535);
        let name = std::str::from_utf8(take(&mut b, n as usize)?)?.replace('\\', "/");
        if !b.is_empty() {
            return Ok(None);
        }
        let mut link = None;
        let mut digest = None;
        let mut version = None;
        let mut crypt = None;
        let mut nanos = 0;
        while !extras.is_empty() {
            let n = number(&mut extras)?;
            let mut x = take(&mut extras, n as usize)?;
            match number(&mut x)? {
                1 if crypt.is_none() => {
                    crypt = Some(super::protected::Record::parse(x, true)?);
                    continue;
                }
                5 if link.is_none() && packed == 0 && !dir => {
                    let kind = match number(&mut x)? {
                        1 | 2 => 4,
                        4 => 5,
                        _ => return Ok(None),
                    };
                    let _flags = number(&mut x)?;
                    let len = number(&mut x)?;
                    ensure!(
                        len == x.len() as u64 && len > 0 && len <= 65535,
                        "invalid RAR link"
                    );
                    let target = std::str::from_utf8(x)?.replace('\\', "/");
                    ensure!(!target.contains('\0'));
                    link = Some((kind, target.into_bytes()));
                    continue;
                }
                2 if digest.is_none() => {
                    if number(&mut x)? != 0 {
                        // Незнакомый алгоритм дополнительного хеша не заменяет
                        // обязательную проверку CRC уже прочитанной записи.
                        if crc.is_some() {
                            continue;
                        }
                        return Ok(None);
                    }
                    digest = Some(<[u8; 32]>::try_from(x)?);
                    continue;
                }
                4 if version.is_none() => {
                    if number(&mut x)? != 0 || dir {
                        return Ok(None);
                    }
                    let revision = number(&mut x)?;
                    ensure!(revision > 0 && x.is_empty(), "invalid RAR5 revision");
                    version = Some(revision);
                    continue;
                }
                6 => {
                    // Имя и идентификаторы владельца не дают права менять UID/GID
                    // при извлечении. Проверяем структуру и оставляем владельца процесса.
                    let fields = number(&mut x)?;
                    if fields & !15 != 0 {
                        return Ok(None);
                    }
                    for bit in [1, 2] {
                        if fields & bit != 0 {
                            let len = number(&mut x)?;
                            ensure!(len <= 65535);
                            std::str::from_utf8(take(&mut x, len as usize)?)?;
                        }
                    }
                    for bit in [4, 8] {
                        if fields & bit != 0 {
                            u32::try_from(number(&mut x)?)?;
                        }
                    }
                    ensure!(x.is_empty());
                    continue;
                }
                3 => (),
                _ => return Ok(None),
            }
            let tf = number(&mut x)?;
            if tf & 1 == 0 {
                for flag in [2, 4, 8] {
                    if tf & flag == 0 {
                        continue;
                    }
                    let t = u64::from_le_bytes(take(&mut x, 8)?.try_into()?);
                    if flag == 2 {
                        let Some(ticks) = t.checked_sub(116444736000000000) else {
                            return Ok(None);
                        };
                        let Ok(seconds) = u32::try_from(ticks / 10000000) else {
                            return Ok(None);
                        };
                        time = Some(seconds);
                        nanos = ((ticks % 10000000) * 100) as u32;
                    }
                }
                continue;
            }
            for flag in [2, 4, 8] {
                if tf & flag != 0 {
                    let value = word(&mut x)?;
                    if flag == 2 {
                        time = Some(value)
                    }
                }
            }
            if tf & 18 == 18 {
                nanos = word(&mut x)?;
                ensure!(nanos < 1_000_000_000)
            }
        }
        let stored = method & 0x380 == 0;
        if size > usize::MAX as u64 / 2 || packed > usize::MAX as u64 / 2 {
            return Ok(None);
        }
        if link.is_none()
            && (!dir && crc.is_none() && digest.is_none()
                || host == 1 && !matches!(attr & 0o170000, 0 | 0o100000 | 0o040000))
        {
            return Ok(None);
        }
        ensure!(!dir || size == 0 && packed == 0);
        // Как в 7-Zip, старые версии не занимают путь актуального файла.
        // Проверка уникальности ниже также ловит коллизии с каталогом [VER].
        let name = if let Some(revision) = version {
            let path = format!("[VER]/{revision}/{name}");
            ensure!(path.len() <= 65535);
            path
        } else if dir {
            name.trim_end_matches('/').to_owned()
        } else {
            name
        };
        for part in name.split('/') {
            crate::validate(part)?
        }
        ensure!(names.insert(name.clone()) && entries.len() < 1_000_000);
        total += size;
        ensure!(total <= 1 << 44);
        let modified = time.map(|t| UNIX_EPOCH + Duration::new(t as u64, nanos));
        let mode = if host == 1 {
            Some(attr as u32 & 0o777)
        } else if !dir && attr & 1 != 0 {
            Some(0o444)
        } else {
            None
        };
        let day = modified.map_or(0, |t| {
            let d = OffsetDateTime::from(t);
            d.year() as u32 * 10000 + d.month() as u32 * 100 + d.day() as u32
        });
        meta.push((name.as_bytes().to_vec(), MemberMeta { modified, mode }));
        rows.push(Row {
            name,
            size,
            directory: dir,
            encrypted: crypt.is_some() || encryption.is_some(),
            day,
        });
        entries.push(Entry {
            version: 50,
            old_password: false,
            digest,
            salt: None,
            link,
            crypt,
            pieces: vec![super::parts::Piece {
                file: index,
                position: offset,
                digest: if flags & 16 != 0 { digest } else { None },
                length: packed as usize,
                crc: if flags & 16 != 0 { crc } else { None },
            }],
            split: ((flags >> 3) & 3) as u8,
            packed: packed as usize,
            window: window as usize,
            solid: method & 64 != 0,
            stored,
            crc,
        });
        file.seek(SeekFrom::Start(offset + packed))?;
    }
    Ok(Some((
        Archive {
            files: vec![file],
            more,
            entries,
            classic: false,
            password: password.map(|p| zeroize::Zeroizing::new(p.to_vec())),
        },
        rows,
        meta,
    )))
}
struct Stored<'a> {
    input: std::io::Take<&'a File>,
    crc: zyl_codecs::crc32::Hasher,
}
impl Read for Stored<'_> {
    fn read(&mut self, buf: &mut [u8]) -> std::io::Result<usize> {
        let n = self.input.read(buf)?;
        self.crc.update(&buf[..n]);
        Ok(n)
    }
}
impl Archive {
    pub(super) fn visit(
        &self,
        rows: &[Row],
        selected: Option<usize>,
        mut accept: impl FnMut(usize, &mut dyn Read) -> Result<()>,
    ) -> Result<()> {
        let mut decoder = Decoder::default();
        let mut early = super::early::Decoder::default();
        let mut rar20 = super::rar20::Decoder::default();
        let mut legacy = super::classic_lz::State::default();
        let mut data = Vec::new();
        let mut start = selected.unwrap_or(0);
        while start > 0 && (self.entries[start].solid || rows[start].directory) {
            start -= 1
        }
        for (i, row) in rows
            .iter()
            .enumerate()
            .take(selected.map_or(rows.len(), |v| v + 1))
            .skip(start)
        {
            crate::control::checkpoint()?;
            if row.directory {
                if selected.is_none() {
                    accept(i, &mut std::io::empty())?
                }
                continue;
            }
            let e = &self.entries[i];
            if let Some((_, target)) = &e.link {
                if selected.is_none() {
                    accept(i, &mut target.as_slice())?
                }
                continue;
            }
            if (!self.classic || e.version == 29 || e.stored && !e.old_password && e.version != 13)
                && (e.packed as u64 > LIMIT || row.size > LIMIT)
                && (!e.stored
                    || e.salt.is_some()
                    || e.crypt.is_some()
                    || e.digest.is_some()
                    || e.pieces.len() != 1)
            {
                let keys = e
                    .crypt
                    .as_ref()
                    .map(|c| c.keys(self.password.as_ref().map(|v| v.as_slice())))
                    .transpose()?;
                let check = super::large::Check {
                    entry: e,
                    keys: keys.as_ref(),
                };
                let input = super::large::Input::new(
                    &self.files,
                    e,
                    keys.as_ref(),
                    self.password.as_ref().map(|v| v.as_slice()),
                )?;
                let size = row.size as usize;
                super::output::stream(
                    size,
                    check,
                    |writer| {
                        if e.stored {
                            ensure!(
                                !e.solid && self.entries.get(i + 1).is_none_or(|next| !next.solid)
                            );
                            ensure!(
                                e.packed
                                    == if e.crypt.is_some() || e.salt.is_some() {
                                        size.next_multiple_of(16)
                                    } else {
                                        size
                                    }
                            );
                            ensure!(std::io::copy(&mut input.take(row.size), writer)? == row.size);
                            Ok(())
                        } else {
                            if self.classic {
                                let mut src = input;
                                let bits = super::huffman::Bits::stream(&mut src, e.packed)?;
                                let tail = legacy.decode_to(
                                    bits,
                                    size,
                                    e.window,
                                    e.solid,
                                    Some(writer),
                                )?;
                                writer.write_all(&tail)?;
                                // Дочитываем дополнение и проверяем CRC томов.
                                std::io::copy(&mut src, &mut std::io::sink())?;
                                return Ok(());
                            }
                            decoder.stream(
                                input.take(e.packed as u64),
                                size,
                                e.window,
                                e.solid,
                                writer,
                                e.crypt.is_some(),
                            )
                        }
                    },
                    |reader| {
                        if selected.is_none_or(|v| v == i) {
                            accept(i, reader)
                        } else {
                            Ok(())
                        }
                    },
                )?;
                continue;
            }
            // Крупные Store без шифрования читаются ограниченным потоком. Файл
            // публикуется внешним приёмником только после успешной проверки CRC.
            if e.stored && (e.packed as u64 > LIMIT || row.size > LIMIT) {
                ensure!(
                    e.pieces.len() == 1
                        && e.stored
                        && e.packed as u64 == row.size
                        && e.digest.is_none()
                        && e.crypt.is_none()
                        && e.salt.is_none()
                        && !e.solid
                        && self.entries.get(i + 1).is_none_or(|next| !next.solid),
                    "unsupported large RAR member"
                );
                let piece = &e.pieces[0];
                let mut file = &self.files[piece.file];
                file.seek(SeekFrom::Start(piece.position))?;
                let mut stream = Stored {
                    input: file.take(row.size),
                    crc: zyl_codecs::crc32::Hasher::new(),
                };
                if selected.is_none_or(|v| v == i) {
                    accept(i, &mut stream)?;
                }
                std::io::copy(&mut stream, &mut std::io::sink())?;
                ensure!(
                    stream.input.limit() == 0 && Some(stream.crc.finalize()) == e.crc,
                    "RAR checksum mismatch"
                );
                continue;
            }
            let checksum = if e.version == 13 {
                super::rar13::checksum
            } else {
                zyl_codecs::crc32::hash
            };
            data.clear();
            let mut prefix_sum = 0;
            for piece in &e.pieces {
                let mut file = &self.files[piece.file];
                file.seek(SeekFrom::Start(piece.position))?;
                let start = data.len();
                data.resize(start + piece.length, 0);
                file.read_exact(&mut data[start..])?;
                if let Some(hash) = piece.digest {
                    ensure!(
                        super::blake2sp::digest(&data[start..]) == hash,
                        "RAR split BLAKE2sp"
                    );
                }
                if let Some(check) = piece.crc {
                    let actual = if e.version == 13 {
                        prefix_sum = super::rar13::extend_checksum(prefix_sum, &data[start..]);
                        prefix_sum
                    } else {
                        checksum(&data[start..])
                    };
                    ensure!(actual == check, "RAR split checksum")
                }
            }
            let password = self.password.as_ref().map(|v| v.as_slice());
            if e.old_password {
                let key = password.context("RAR password required")?;
                ensure!(
                    !key.is_empty() && key.len() <= 128 && !key.contains(&0),
                    "invalid legacy password"
                );
                super::early::password::decrypt(&mut data, key, e.version);
            }
            if let Some(salt) = &e.salt {
                super::classic_crypto::Keys::derive(password, salt)?.decrypt(&mut data)?;
                if e.stored {
                    ensure!(data.len() == (row.size as usize).next_multiple_of(16));
                    data.truncate(row.size as usize)
                }
            }
            let keys = if let Some(crypt) = &e.crypt {
                let keys = crypt.keys(self.password.as_ref().map(|v| v.as_slice()))?;
                crypt.decrypt(&keys, &mut data)?;
                if e.stored {
                    ensure!(data.len() == (row.size as usize).next_multiple_of(16));
                    data.truncate(row.size as usize)
                }
                Some(keys)
            } else {
                None
            };
            let bytes = if self.classic && !e.stored && matches!(e.version, 13 | 15) {
                early.decode(&data, row.size as usize, e.solid)?
            } else if self.classic && !e.stored && matches!(e.version, 20 | 26) {
                rar20.decode(&data, row.size as usize, e.window, e.solid)?
            } else if self.classic && !e.stored {
                legacy.standalone = rows.len() == 1;
                legacy.decode(&data, row.size as usize, e.window, e.solid)?
            } else {
                decoder.standalone = rows.len() == 1;
                decoder.decode(
                    &data,
                    row.size as usize,
                    e.window,
                    e.solid,
                    e.stored,
                    e.crypt.is_some(),
                )?
            };
            if let Some(expected) = e.digest {
                let hash = super::blake2sp::digest(&bytes);
                let actual = if let Some(ref keys) = keys {
                    keys.authenticate(hash)?
                } else {
                    hash
                };
                ensure!(
                    bool::from(subtle::ConstantTimeEq::ct_eq(
                        actual.as_slice(),
                        expected.as_slice()
                    )),
                    "RAR BLAKE2sp checksum mismatch"
                );
            }
            if e.crc.is_some() {
                ensure!(
                    Some(if let Some(keys) = keys {
                        keys.check(zyl_codecs::crc32::hash(&bytes))?
                    } else {
                        checksum(&bytes)
                    }) == e.crc,
                    "RAR checksum mismatch"
                );
            }
            if selected.is_none_or(|v| v == i) {
                accept(i, &mut bytes.as_slice())?
            }
        }
        Ok(())
    }
}
