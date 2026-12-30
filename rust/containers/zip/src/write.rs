//! Запись ZIP без буферизации целого файла. Локальный заголовок уточняется
//! после закрытия потока, каталог публикуется при явном завершении архива.
use super::{AesMode, CompressionMethod, DateTime, Entry, ZipFile, crypto::Keys};
use byteorder::{LittleEndian as Le, WriteBytesExt};
use std::io::{self, Seek, SeekFrom, Write};
use zyl_codecs::{Compression, write::DeflateEncoder};

/// Настройки одной записи. Пароль заимствуется только при старте.
#[derive(Default, Clone, Copy)]
pub struct SimpleFileOptions<'a> {
    method: CompressionMethod,
    level: Option<i64>,
    password: Option<&'a str>,
    date: DateTime,
    modified_utc: Option<u64>,
    mode: Option<u32>,
    wide: bool,
}
impl<'a> SimpleFileOptions<'a> {
    /// Выбирает Store или Deflate.
    pub fn compression_method(mut self, m: CompressionMethod) -> Self {
        self.method = m;
        self
    }
    /// Задаёт глубину поиска.
    pub fn compression_level(mut self, n: Option<i64>) -> Self {
        self.level = n;
        self
    }
    /// Включает защиту WinZip AES.
    pub fn with_aes_encryption(mut self, _: AesMode, p: &'a str) -> Self {
        self.password = Some(p);
        self
    }
    /// Сохраняет только обычные биты доступа.
    pub fn unix_permissions(mut self, m: u32) -> Self {
        self.mode = Some(m & 511);
        self
    }
    /// Устанавливает время изменения.
    pub fn last_modified_time(mut self, t: DateTime) -> Self {
        self.date = t;
        self
    }
    /// Сохраняет время изменения UTC в единицах FILETIME без округления DOS.
    pub fn modified_utc(mut self, ticks: u64) -> Self {
        self.modified_utc = Some(ticks);
        self
    }
    /// Резервирует ZIP64 в локальной записи.
    pub fn large_file(mut self, yes: bool) -> Self {
        self.wide = yes;
        self
    }
}
fn invalid() -> io::Error {
    io::Error::other("invalid ZIP state or size")
}
const LIMIT: u64 = u32::MAX as u64;
fn header(w: &mut impl Write, e: &Entry, central: bool) -> io::Result<()> {
    let mut extra = vec![];
    let offset = e.offset >= LIMIT;
    if e.wide || (central && offset) {
        extra.write_u16::<Le>(1)?;
        extra.write_u16::<Le>(16 * u16::from(e.wide) + 8 * u16::from(central && offset))?;
        if e.wide {
            extra.write_u64::<Le>(e.size)?;
            extra.write_u64::<Le>(e.packed)?
        }
        if central && offset {
            extra.write_u64::<Le>(e.offset)?
        }
    }
    // Дополнительные метки размещаем один раз в центральном каталоге.
    if central && let Some(ticks) = e.modified_utc {
        extra.extend([10, 0, 32, 0, 0, 0, 0, 0, 1, 0, 24, 0]);
        extra.write_u64::<Le>(ticks)?;
        extra.extend([0; 16]);
    }
    if e.aes.is_some() {
        extra.extend([1, 0x99, 7, 0, 2, 0, b'A', b'E', 3]);
        extra.write_u16::<Le>(e.method)?
    }
    let mut h = Vec::with_capacity(48);
    if central {
        h.extend(b"PK\x01\x02");
        h.extend([63, 3])
    } else {
        h.extend(b"PK\x03\x04")
    }
    h.write_u16::<Le>(if e.aes.is_some() {
        51
    } else if e.wide || offset {
        45
    } else {
        20
    })?;
    h.write_u16::<Le>(e.flags)?;
    h.write_u16::<Le>(if e.aes.is_some() { 99 } else { e.method })?;
    h.write_u16::<Le>(e.date.1)?;
    h.write_u16::<Le>(e.date.0)?;
    h.write_u32::<Le>(e.crc)?;
    for size in [e.packed, e.size] {
        h.write_u32::<Le>(if e.wide { u32::MAX } else { size as u32 })?
    }
    h.write_u16::<Le>(u16::try_from(e.name.len()).map_err(|_| invalid())?)?;
    h.write_u16::<Le>(extra.len() as u16)?;
    if central {
        h.extend([0; 6]);
        h.write_u32::<Le>((e.mode << 16) | if e.name.ends_with(b"/") { 16 } else { 0 })?;
        h.write_u32::<Le>(e.offset.min(LIMIT) as u32)?;
    }
    w.write_all(&h)?;
    w.write_all(&e.name)?;
    w.write_all(&extra)
}
fn entry(name: &str, opts: SimpleFileOptions<'_>, kind: u32) -> io::Result<Entry> {
    if name.is_empty() || name.contains('\0') {
        return Err(invalid());
    }
    let packed = opts.method == CompressionMethod::Deflated;
    Ok(Entry {
        name: name.as_bytes().to_vec(),
        method: if packed { 8 } else { 0 },
        flags: 2048 | u16::from(opts.password.is_some()),
        date: opts.date,
        modified_utc: opts.modified_utc,
        mode: kind
            | opts
                .mode
                .unwrap_or(if kind == 0o040000 { 0o755 } else { 0o644 }),
        wide: opts.wide,
        offset: 0,
        aes: opts.password.map(|_| (2, 3)),
        ..Default::default()
    })
}

/// Готовый незашифрованный элемент ZIP. Поля закрыты, чтобы размер и CRC
/// всегда соответствовали сжатым данным, переданным основному писателю.
pub struct Prepared {
    entry: Entry,
    data: Vec<u8>,
}
impl Prepared {
    /// Более крупные записи передаются обычному потоковому писателю ZIP.
    pub const MAX_BYTES: usize = 24 << 20;

    /// Сжимает короткий файл в памяти. Если Deflate не даёт выигрыша,
    /// сохраняет исходные данные. Защищённые файлы требуют потоковой записи.
    pub fn file(name: &str, opts: SimpleFileOptions<'_>, mut data: Vec<u8>) -> io::Result<Self> {
        Self::file_reusing(name, opts, &mut data)
    }

    /// Готовит незашифрованную запись и оставляет буфер работнику, если
    /// данные сжались. Для Store передаёт исходный буфер писателю без копии.
    /// Ошибка кодирования не публикует частичную запись.
    pub fn file_reusing(
        name: &str,
        opts: SimpleFileOptions<'_>,
        data: &mut Vec<u8>,
    ) -> io::Result<Self> {
        if opts.password.is_some() || data.len() > Self::MAX_BYTES {
            return Err(invalid());
        }
        let mut e = entry(name, opts, 0o100000)?;
        e.size = data.len() as u64;
        let data = if e.method == 8 && opts.level != Some(0) {
            let level = opts.level.unwrap_or(5).clamp(0, 9) as u32;
            let (packed, crc) = DeflateEncoder::encode_zip_checked(data, Compression::new(level))?;
            e.crc = crc;
            if packed.len() < data.len() {
                packed
            } else {
                e.method = 0;
                std::mem::take(data)
            }
        } else {
            e.crc = zyl_codecs::crc32::hash(data);
            e.method = 0;
            std::mem::take(data)
        };
        e.packed = data.len() as u64;
        Ok(Self { entry: e, data })
    }

    /// Читает ровно size байтов с начала файла. При отсутствии выигрыша
    /// возвращается к началу для Store и сверяет CRC обеих копий.
    pub fn bounded_file(
        name: &str,
        opts: SimpleFileOptions<'_>,
        file: &mut std::fs::File,
        size: usize,
    ) -> io::Result<Self> {
        if opts.password.is_some() || size > Self::MAX_BYTES {
            return Err(invalid());
        }
        let mut e = entry(name, opts, 0o100000)?;
        e.size = size as u64;
        let mut data = Vec::new();
        let compress = e.method == 8 && opts.level != Some(0);
        if compress {
            let level = Compression::new(opts.level.unwrap_or(5).clamp(0, 9) as u32);
            (data, e.crc) = DeflateEncoder::encode_bounded(&mut *file, size, level)?;
        }
        if !compress || data.len() >= size {
            if compress {
                file.rewind()?;
            }
            e.method = 0;
            data.resize(size, 0);
            std::io::Read::read_exact(file, &mut data)?;
            let crc = zyl_codecs::crc32::hash(&data);
            if compress && e.crc != crc {
                return Err(io::Error::other("input changed"));
            }
            e.crc = crc;
        }
        e.packed = data.len() as u64;
        Ok(Self { entry: e, data })
    }
    /// Создаёт запись каталога без данных и пароля.
    pub fn directory(name: &str, mut opts: SimpleFileOptions<'_>) -> io::Result<Self> {
        opts.method = CompressionMethod::Stored;
        opts.password = None;
        Ok(Self {
            entry: entry(&format!("{name}/"), opts, 0o040000)?,
            data: Vec::new(),
        })
    }
}

struct Payload<W> {
    out: W,
    keys: Option<Keys>,
}
impl<W: Write> Write for Payload<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        if let Some(k) = &mut self.keys {
            let n = b.len().min(65536);
            let mut bytes = b[..n].to_vec();
            k.encrypt(&mut bytes);
            self.out.write_all(&bytes)?;
            Ok(n)
        } else {
            self.out.write(b)
        }
    }
    fn flush(&mut self) -> io::Result<()> {
        self.out.flush()
    }
}
enum Sink<W: Write> {
    Idle(W),
    Stored(Payload<W>),
    Packed(Box<DeflateEncoder<Payload<W>>>),
}
/// Последовательная запись ZIP с центральным каталогом.
pub struct ZipWriter<W: Write> {
    sink: Option<Sink<W>>,
    entries: Vec<Entry>,
    hash: zyl_codecs::crc32::Hasher,
    start: u64,
}
impl<W: Write + Seek> ZipWriter<W> {
    /// Создаёт пустой архив в текущей позиции.
    pub fn new(out: W) -> Self {
        Self {
            sink: Some(Sink::Idle(out)),
            entries: vec![],
            hash: zyl_codecs::crc32::Hasher::new(),
            start: 0,
        }
    }
    /// Добавляет группу в исходном порядке, запрашивая позицию файла один
    /// раз на группу. После ошибки записи весь временный ZIP нужно отбросить.
    pub fn append_prepared(&mut self, files: Vec<Prepared>) -> io::Result<()> {
        let mut out = self.close()?;
        let mut offset = out.stream_position()?;
        let mut writer = io::BufWriter::with_capacity(256 << 10, &mut out);
        let mut local = Vec::with_capacity(256);
        for Prepared { mut entry, data } in files {
            entry.offset = offset;
            local.clear();
            header(&mut local, &entry, false)?;
            writer.write_all(&local)?;
            writer.write_all(&data)?;
            offset = offset
                .checked_add(local.len() as u64 + entry.packed)
                .ok_or_else(invalid)?;
            self.entries.push(entry);
        }
        writer.flush()?;
        drop(writer);
        self.sink = Some(Sink::Idle(out));
        Ok(())
    }
    fn close(&mut self) -> io::Result<W> {
        let p = match self.sink.take().ok_or_else(invalid)? {
            Sink::Idle(w) => return Ok(w),
            Sink::Stored(p) => p,
            Sink::Packed(p) => p.finish()?,
        };
        self.finish_payload(p)
    }
    fn finish_payload(&mut self, mut p: Payload<W>) -> io::Result<W> {
        let e = self.entries.last_mut().ok_or_else(invalid)?;
        let crc = std::mem::replace(&mut self.hash, zyl_codecs::crc32::Hasher::new()).finalize();
        if let Some(keys) = p.keys {
            keys.finish(&mut p.out)?
        } else {
            e.crc = crc
        }
        let end = p.out.stream_position()?;
        e.packed = end - self.start;
        if !e.wide && e.size.max(e.packed) >= LIMIT {
            return Err(invalid());
        }
        p.out.seek(SeekFrom::Start(e.offset))?;
        header(&mut p.out, e, false)?;
        p.out.seek(SeekFrom::Start(end))?;
        Ok(p.out)
    }
    fn begin_payload(
        &mut self,
        name: &str,
        opts: SimpleFileOptions<'_>,
        kind: u32,
    ) -> io::Result<Payload<W>> {
        let mut e = entry(name, opts, kind)?;
        let mut out = self.close()?;
        e.offset = out.stream_position()?;
        header(&mut out, &e, false)?;
        self.start = out.stream_position()?;
        let keys = opts
            .password
            .map(|p| Keys::start(&mut out, p.as_bytes()))
            .transpose()?;
        self.entries.push(e);
        Ok(Payload { out, keys })
    }
    fn begin(&mut self, name: &str, opts: SimpleFileOptions<'_>, kind: u32) -> io::Result<()> {
        let p = self.begin_payload(name, opts, kind)?;
        let packed = opts.method == CompressionMethod::Deflated;
        self.sink = Some(if packed {
            Sink::Packed(Box::new(DeflateEncoder::new(
                p,
                Compression::new(opts.level.unwrap_or(5).clamp(0, 9) as u32),
            )))
        } else {
            Sink::Stored(p)
        });
        Ok(())
    }

    /// Читает файл известного размера. При ошибке ввода, кодирования или
    /// записи вызывающий код должен отбросить весь временный архив.
    pub fn add_reader(
        &mut self,
        name: &str,
        opts: SimpleFileOptions<'_>,
        input: &mut impl io::Read,
        size: u64,
    ) -> io::Result<()> {
        #[cfg(feature = "parallel-zip")]
        if size > Prepared::MAX_BYTES as u64
            && opts.method == CompressionMethod::Deflated
            && opts.level != Some(0)
        {
            let mut payload = self.begin_payload(name, opts, 0o100000)?;
            let level = Compression::new(opts.level.unwrap_or(5).clamp(1, 9) as u32);
            zyl_codecs::write::parallel_zip(input, &mut payload, size, level, &mut self.hash)?;
            self.entries.last_mut().ok_or_else(invalid)?.size = size;
            self.sink = Some(Sink::Idle(self.finish_payload(payload)?));
            return Ok(());
        }
        self.start_file(name, opts)?;
        let copied = if size >= 1 << 20 {
            let mut buffered = io::BufReader::with_capacity(256 << 10, input);
            io::copy(&mut buffered, self)?
        } else {
            io::copy(input, self)?
        };
        if copied != size {
            return Err(invalid());
        }
        Ok(())
    }
    /// Завершает предыдущий файл и открывает новую запись.
    pub fn start_file(
        &mut self,
        name: impl AsRef<str>,
        opts: SimpleFileOptions<'_>,
    ) -> io::Result<()> {
        self.begin(name.as_ref(), opts, 0o100000)
    }
    /// Добавляет каталог без потока данных.
    pub fn add_directory(
        &mut self,
        name: impl AsRef<str>,
        mut opts: SimpleFileOptions<'_>,
    ) -> io::Result<()> {
        opts.method = CompressionMethod::Stored;
        opts.password = None;
        self.begin(
            &format!("{}/", name.as_ref().trim_end_matches('/')),
            opts,
            0o040000,
        )
    }
    /// Сохраняет цель ссылки как текст.
    pub fn add_symlink(
        &mut self,
        name: impl AsRef<str>,
        target: impl AsRef<str>,
        opts: SimpleFileOptions<'_>,
    ) -> io::Result<()> {
        self.begin(name.as_ref(), opts, 0o120000)?;
        self.write_all(target.as_ref().as_bytes())
    }
    /// Копирует неизменённую запись без повторного сжатия.
    pub fn raw_copy_file_rename(
        &mut self,
        mut src: ZipFile<'_>,
        name: impl AsRef<str>,
    ) -> io::Result<()> {
        let mut out = self.close()?;
        if src.encrypted() || !src.raw {
            return Err(invalid());
        }
        let old = src.e;
        let e = Entry {
            name: name.as_ref().as_bytes().to_vec(),
            method: old.method,
            flags: 2048,
            date: old.date,
            modified_utc: old.modified_utc,
            crc: old.crc,
            mode: old.mode,
            size: old.size,
            packed: old.packed,
            wide: old.size.max(old.packed) >= LIMIT,
            offset: out.stream_position()?,
            ..Default::default()
        };
        header(&mut out, &e, false)?;
        if io::copy(&mut src, &mut out)? != e.packed {
            return Err(invalid());
        }
        self.entries.push(e);
        self.sink = Some(Sink::Idle(out));
        Ok(())
    }
    /// Записывает каталог и обе концевые записи при необходимости ZIP64.
    pub fn finish(mut self) -> io::Result<W> {
        let mut out = self.close()?;
        let start = out.stream_position()?;
        let mut buf = io::BufWriter::new(&mut out);
        for e in &self.entries {
            header(&mut buf, e, true)?
        }
        buf.flush()?;
        drop(buf);
        let pos = out.stream_position()?;
        let size = pos - start;
        let n = self.entries.len() as u64;
        if n >= 65535 || start >= LIMIT || size >= LIMIT {
            out.write_all(b"PK\x06\x06")?;
            out.write_u64::<Le>(44)?;
            out.write_all(&[45, 3, 45, 0])?;
            for value in [0, n, n, size, start] {
                out.write_u64::<Le>(value)?
            }
            out.write_all(b"PK\x06\x07")?;
            out.write_u32::<Le>(0)?;
            out.write_u64::<Le>(pos)?;
            out.write_u32::<Le>(1)?;
        }
        out.write_all(b"PK\x05\x06")?;
        out.write_u32::<Le>(0)?;
        for _ in 0..2 {
            out.write_u16::<Le>(n.min(65535) as u16)?
        }
        out.write_u32::<Le>(size.min(LIMIT) as u32)?;
        out.write_u32::<Le>(start.min(LIMIT) as u32)?;
        out.write_u16::<Le>(0)?;
        out.flush()?;
        Ok(out)
    }
}
impl<W: Write> Write for ZipWriter<W> {
    fn write(&mut self, b: &[u8]) -> io::Result<usize> {
        let n = match self.sink.as_mut().ok_or_else(invalid)? {
            Sink::Stored(p) => p.write(b)?,
            Sink::Packed(p) => p.write(b)?,
            _ => return Err(invalid()),
        };
        self.entries.last_mut().ok_or_else(invalid)?.size += n as u64;
        self.hash.update(&b[..n]);
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        match self.sink.as_mut().ok_or_else(invalid)? {
            Sink::Stored(p) => p.flush(),
            Sink::Packed(p) => p.flush(),
            Sink::Idle(w) => w.flush(),
        }
    }
}
