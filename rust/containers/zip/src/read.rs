//! Разбор каталога ZIP/ZIP64 с проверкой смещений. Данные записи
//! читаются строго до границы сжатого потока, даже при наличии дескриптора.
use super::{DateTime, Entry, crypto::Protected};
use anyhow::{Context, Result, bail, ensure};
use byteorder::{ByteOrder, LittleEndian as Le, ReadBytesExt};
use std::io::{self, BufRead, BufReader, Read, Seek, SeekFrom};

// Буфер читает данные с опережением. Храним позицию его источника,
// чтобы не запрашивать её у ОС перед каждым локальным заголовком ZIP.
// После ошибки позиционирования следующая операция уточнит смещение.
struct Positioned<R> {
    inner: R,
    offset: Option<u64>,
}

impl<R: Read> Read for Positioned<R> {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        let offset = self.offset.take();
        let n = self.inner.read(buf)?;
        self.offset = offset.and_then(|v| v.checked_add(n as u64));
        Ok(n)
    }
}

impl<R: Seek> Seek for Positioned<R> {
    fn seek(&mut self, from: SeekFrom) -> io::Result<u64> {
        self.offset = None;
        let pos = self.inner.seek(from)?;
        self.offset = Some(pos);
        Ok(pos)
    }
    fn stream_position(&mut self) -> io::Result<u64> {
        if let Some(pos) = self.offset {
            return Ok(pos);
        }
        let pos = self.inner.stream_position()?;
        self.offset = Some(pos);
        Ok(pos)
    }
}

/// Индекс исходного потока без копирования содержимого файлов.
pub struct ZipArchive<R> {
    source: BufReader<Positioned<R>>,
    entries: Vec<Entry>,
    end: u64,
}

fn index(r: &mut (impl Read + Seek)) -> Result<(u64, u64, u64)> {
    let len = r.seek(SeekFrom::End(0))?;
    let n = len.min(65557) as usize;
    r.seek(SeekFrom::End(-(n as i64)))?;
    let mut tail = vec![0; n];
    r.read_exact(&mut tail)?;
    let at = tail
        .windows(22)
        .enumerate()
        .rfind(|(i, v)| {
            v.starts_with(b"PK\x05\x06") && i + 22 + Le::read_u16(&v[20..]) as usize == n
        })
        .map(|(i, _)| i)
        .context("missing ZIP directory")?;
    let h = &tail[at..];
    ensure!(
        Le::read_u32(&h[4..]) == 0,
        "multi-disk ZIP requires joined volumes"
    );
    let mut count = Le::read_u16(&h[10..]) as u64;
    let mut size = Le::read_u32(&h[12..]) as u64;
    let mut offset = Le::read_u32(&h[16..]) as u64;
    let mut boundary = len - (n - at) as u64;
    if boundary >= 20 {
        r.seek(SeekFrom::Start(boundary - 20))?;
        if r.read_u32::<Le>()? == 0x07064b50 {
            ensure!(r.read_u32::<Le>()? == 0);
            let wide = r.read_u64::<Le>()?;
            ensure!(r.read_u32::<Le>()? == 1 && wide <= boundary - 20);
            r.seek(SeekFrom::Start(wide))?;
            ensure!(r.read_u32::<Le>()? == 0x06064b50);
            let length = r.read_u64::<Le>()?;
            ensure!(
                length >= 44
                    && wide.checked_add(length).and_then(|v| v.checked_add(32)) == Some(boundary)
            );
            r.read_u32::<Le>()?;
            ensure!(r.read_u64::<Le>()? == 0);
            let disk = r.read_u64::<Le>()?;
            count = r.read_u64::<Le>()?;
            ensure!(disk == count);
            size = r.read_u64::<Le>()?;
            offset = r.read_u64::<Le>()?;
            boundary = wide;
        }
    }
    ensure!(count <= size / 46 && count <= 16_777_216 && size <= boundary);
    let start = boundary - size;
    ensure!(start >= offset);
    Ok((count, start, start - offset))
}

fn parse(r: &mut impl Read, base: u64) -> Result<Entry> {
    let mut h = [0; 46];
    r.read_exact(&mut h)?;
    ensure!(
        h.starts_with(b"PK\x01\x02") && Le::read_u16(&h[34..]) == 0,
        "invalid ZIP directory"
    );
    let u = |p| Le::read_u16(&h[p..]);
    let big = |p| Le::read_u32(&h[p..]) as u64;
    let mut e = Entry {
        flags: u(8),
        method: u(10),
        date: DateTime(u(14), u(12)),
        modified_utc: None,
        crc: big(16) as u32,
        packed: big(20),
        size: big(24),
        offset: big(42),
        mode: if h[5] == 3 { (big(38) >> 16) as u32 } else { 0 },
        ..Default::default()
    };
    e.name.resize(u(28) as usize, 0);
    r.read_exact(&mut e.name)?;
    ensure!(!e.name.contains(&0) && !e.name.is_empty());
    e.text = String::from_utf8_lossy(&e.name).into_owned();
    let mut fields = vec![0; u(30) as usize];
    r.read_exact(&mut fields)?;
    ensure!(io::copy(&mut r.take(u(32) as u64), &mut io::sink())? == u(32) as u64);
    let mut extra = fields.as_slice();
    while extra.len() >= 4 {
        let tag = extra.read_u16::<Le>()?;
        let n = extra.read_u16::<Le>()? as usize;
        ensure!(extra.len() >= n);
        let mut x = &extra[..n];
        extra = &extra[n..];
        match tag {
            1 => {
                for v in [&mut e.size, &mut e.packed, &mut e.offset] {
                    if *v == u32::MAX as u64 {
                        *v = x.read_u64::<Le>()?
                    }
                }
            }
            0x5455 if n >= 5 && x[0] & 1 != 0 && e.modified_utc.is_none() => {
                let seconds = i64::from(Le::read_i32(&x[1..]));
                e.modified_utc = Some(((seconds + 11_644_473_600) * 10_000_000) as u64);
            }
            10 if n >= 4 => {
                x = &x[4..];
                while x.len() >= 4 {
                    let id = x.read_u16::<Le>()?;
                    let len = x.read_u16::<Le>()? as usize;
                    let Some(field) = x.get(..len) else { break };
                    if id == 1 && len == 24 {
                        let ticks = Le::read_u64(field);
                        if ticks != 0 && ticks <= i64::MAX as u64 {
                            e.modified_utc = Some(ticks)
                        }
                    }
                    x = &x[len..];
                }
            }
            0x9901 => {
                ensure!(e.method == 99 && e.flags & 1 != 0 && n == 7 && &x[2..4] == b"AE");
                let v = Le::read_u16(x);
                ensure!(matches!(v, 1 | 2));
                e.aes = Some((v, x[4]));
                e.method = Le::read_u16(&x[5..]);
            }
            0x7075
                if n > 5
                    && x[0] == 1
                    && Le::read_u32(&x[1..]) == zyl_codecs::crc32::hash(&e.name) =>
            {
                e.text = std::str::from_utf8(&x[5..])?.to_owned();
            }
            _ => {}
        }
    }
    e.offset = e.offset.checked_add(base).context("ZIP offset overflow")?;
    Ok(e)
}

impl<R: Read + Seek> ZipArchive<R> {
    /// Проверяет структуру каталога до обращения к телам записей.
    pub fn new(mut source: R) -> Result<Self> {
        let (count, end, base) = index(&mut source)?;
        source.seek(SeekFrom::Start(end))?;
        let mut r = BufReader::new(&mut source);
        let mut entries = Vec::with_capacity(count.min(65536) as usize);
        for _ in 0..count {
            let entry = parse(&mut r, base)?;
            ensure!(
                entry.offset < end && entry.packed <= end - entry.offset && entry.size <= 1 << 44
            );
            entries.push(entry);
        }
        Ok(Self {
            source: BufReader::with_capacity(
                128 << 10,
                Positioned {
                    inner: source,
                    offset: None,
                },
            ),
            entries,
            end,
        })
    }
    /// Возвращает имена из уже проверенного центрального каталога.
    /// Локальный заголовок по-прежнему сверяется при открытии каждой записи.
    pub fn raw_names(&self) -> impl Iterator<Item = &[u8]> {
        self.entries.iter().map(|entry| entry.name.as_slice())
    }
    /// Количество записей, включая каталоги.
    pub fn len(&self) -> usize {
        self.entries.len()
    }
    /// Возвращает true для пустого архива.
    pub fn is_empty(&self) -> bool {
        self.entries.is_empty()
    }
    /// Открывает единственную запись с точным совпадением имени.
    pub fn by_name(&mut self, name: &str) -> Result<ZipFile<'_>> {
        let mut found = self
            .entries
            .iter()
            .enumerate()
            .filter(|(_, e)| e.text == name);
        let i = found.next().context("missing ZIP entry")?.0;
        ensure!(found.next().is_none(), "ambiguous ZIP entry");
        self.by_index(i)
    }
    /// Возвращает параметры обычного файла Deflate только для независимой
    /// распаковки. Локальный заголовок проверяется затем в by_index_raw.
    pub fn deflate_info(&self, i: usize) -> Option<(u64, u64, u32)> {
        self.parallel_info(i)
            .filter(|_| self.entries[i].method == 8)
    }

    /// Параметры независимой записи Store или Deflate. Для Store проверяем
    /// совпадение размеров до выделения памяти и чтения сырого потока.
    pub fn parallel_info(&self, i: usize) -> Option<(u64, u64, u32)> {
        // Короткие Store на NTFS быстрее проходят через фоновый писатель.
        let store_min = if cfg!(windows) { (128 << 10) + 1 } else { 4096 };
        self.raw_info(i, store_min)
    }

    /// Возвращает размер, длину потока и CRC короткой записи Store,
    /// если её можно проверить без расшифрования и разбора ссылок.
    #[cfg(windows)]
    pub fn short_store_info(&self, i: usize) -> Option<(u64, u64, u32)> {
        let e = self.entries.get(i)?;
        if e.method != 0 || e.size > 128 << 10 {
            return None;
        }
        self.raw_info(i, 4096)
    }

    fn raw_info(&self, i: usize, store_min: u64) -> Option<(u64, u64, u32)> {
        let e = self.entries.get(i)?;
        ((e.method == 8
            || (e.method == 0 && e.size == e.packed && (store_min..=1 << 20).contains(&e.size)))
            && e.aes.is_none()
            && e.flags & 1 == 0
            && !e.name.ends_with(b"/")
            && !e.name.ends_with(b"\\")
            && !matches!(e.mode & 0o170000, 0o120000 | 0o040000))
        .then_some((e.size, e.packed, e.crc))
    }
    /// Открывает запись без пароля.
    pub fn by_index(&mut self, i: usize) -> Result<ZipFile<'_>> {
        self.open(i, None, false)
    }
    /// Открывает зашифрованную запись. Проверка целостности требует чтения до конца.
    pub fn by_index_decrypt(&mut self, i: usize, password: &[u8]) -> Result<ZipFile<'_>> {
        self.open(i, Some(password), false)
    }
    /// Предоставляет метаданные и сжатое представление записи.
    pub fn by_index_raw(&mut self, i: usize) -> Result<ZipFile<'_>> {
        self.open(i, None, true)
    }
    fn open(&mut self, i: usize, password: Option<&[u8]>, raw: bool) -> Result<ZipFile<'_>> {
        let e = self.entries.get(i).context("ZIP entry index")?;
        let r = &mut self.source;
        // В обычном ZIP следующая запись уже в буфере. Абсолютный seek
        // сбросил бы прочитанные вперёд данные при каждом открытии.
        let pos = r.stream_position()?;
        if let Some(delta) = e
            .offset
            .checked_sub(pos)
            .filter(|&n| n <= r.buffer().len() as u64)
        {
            r.consume(delta as usize);
        } else {
            r.seek(SeekFrom::Start(e.offset))?;
        }
        let mut h = [0; 30];
        r.read_exact(&mut h)?;
        ensure!(h.starts_with(b"PK\x03\x04") && (Le::read_u16(&h[6..]) ^ e.flags) & 1 == 0);
        ensure!(Le::read_u16(&h[8..]) == if e.aes.is_some() { 99 } else { e.method });
        let len = Le::read_u16(&h[26..]) as usize;
        ensure!(len == e.name.len());
        // Сверяем даже имена, пересекающие границу окна, без выделения копии.
        let mut name = e.name.as_slice();
        while !name.is_empty() {
            let bytes = r.fill_buf()?;
            let count = name.len().min(bytes.len());
            ensure!(
                count > 0 && bytes[..count] == name[..count],
                "ZIP local name mismatch"
            );
            r.consume(count);
            name = &name[count..];
        }
        let start = e
            .offset
            .checked_add(30 + len as u64 + Le::read_u16(&h[28..]) as u64)
            .context("ZIP offset")?;
        ensure!(start <= self.end && e.packed <= self.end - start);
        r.seek_relative(i64::from(Le::read_u16(&h[28..])))?;
        let mut stream: Box<dyn Read + '_> = Box::new(r.take(e.packed));
        if !raw {
            if e.flags & 1 != 0 {
                let check = if e.flags & 8 != 0 {
                    h[11]
                } else {
                    (e.crc >> 24) as u8
                };
                stream = Box::new(Protected::open(
                    stream,
                    password.context("password required")?,
                    e.aes.map(|a| a.1),
                    e.packed,
                    check,
                )?);
            }
            match e.method {
                0 => {}
                8 => {
                    stream = Box::new(Inflated(Some(zyl_codecs::bufread::DeflateDecoder::new(
                        BufReader::new(stream),
                    ))))
                }
                _ => bail!("unsupported ZIP method {}", e.method),
            }
        }
        Ok(ZipFile {
            e,
            stream,
            start,
            raw,
            read: 0,
            hash: zyl_codecs::crc32::Hasher::new(),
        })
    }
}

// После последнего блока нельзя игнорировать хвост шифротекста.
// Дополнительное чтение также завершает проверку тега AES.
struct Inflated<R>(Option<zyl_codecs::bufread::DeflateDecoder<BufReader<R>>>);
impl<R: Read> Read for Inflated<R> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        let Some(inner) = self.0.as_mut() else {
            return Ok(0);
        };
        let n = inner.read(b)?;
        if n == 0 && !b.is_empty() {
            if let Some(decoder) = self.0.take() {
                if decoder.into_inner().read(&mut [0])? != 0 {
                    return Err(io::Error::other("trailing ZIP data"));
                }
            }
        }
        Ok(n)
    }
}
/// Одно открытое содержимое архива. При полном чтении проверяются длина и CRC.
pub struct ZipFile<'a> {
    pub(super) e: &'a Entry,
    stream: Box<dyn Read + 'a>,
    start: u64,
    pub(super) raw: bool,
    read: u64,
    hash: zyl_codecs::crc32::Hasher,
}
impl ZipFile<'_> {
    /// Возвращает true для записей без сжатия (метод Store).
    pub fn is_stored(&self) -> bool {
        self.e.method == 0
    }
    /// Исходные байты имени.
    pub fn name_raw(&self) -> &[u8] {
        &self.e.name
    }
    /// Unicode-имя из каталога.
    pub fn name(&self) -> &str {
        &self.e.text
    }
    /// Размер после распаковки.
    pub fn size(&self) -> u64 {
        self.e.size
    }
    /// Размер хранимого потока.
    pub fn compressed_size(&self) -> u64 {
        self.e.packed
    }
    /// Абсолютная позиция данных.
    pub fn data_start(&self) -> u64 {
        self.start
    }
    /// Признак защиты паролем.
    pub fn encrypted(&self) -> bool {
        self.e.flags & 1 != 0
    }
    /// Признак каталога.
    pub fn is_dir(&self) -> bool {
        self.name().ends_with(['/', '\\']) || self.e.mode & 0o170000 == 0o040000
    }
    /// Признак символической ссылки Unix.
    pub fn is_symlink(&self) -> bool {
        self.e.mode & 0o170000 == 0o120000
    }
    /// Признак обычного файла.
    pub fn is_file(&self) -> bool {
        !self.is_dir() && !self.is_symlink()
    }
    /// Исходный режим доступа.
    pub fn unix_mode(&self) -> Option<u32> {
        (self.e.mode != 0).then_some(self.e.mode)
    }
    /// Возвращает расширенное время изменения UTC (100 нс с 1601 года).
    pub fn modified_utc(&self) -> Option<u64> {
        self.e.modified_utc
    }
    /// Дата последнего изменения.
    pub fn last_modified(&self) -> Option<DateTime> {
        DateTime::try_from_msdos(self.e.date.0, self.e.date.1).ok()
    }
}
impl Read for ZipFile<'_> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        if b.is_empty() || self.raw {
            return self.stream.read(b);
        }
        let n = self.stream.read(b)?;
        self.read += n as u64;
        self.hash.update(&b[..n]);
        if self.read > self.e.size
            || (n == 0 && self.read != self.e.size)
            || (self.read == self.e.size
                && ((n != 0 && self.stream.read(&mut [0])? != 0)
                    || (self.e.aes.map(|v| v.0) != Some(2)
                        && self.hash.clone().finalize() != self.e.crc)))
        {
            return Err(io::Error::other("ZIP checksum or length mismatch"));
        }
        Ok(n)
    }
}
