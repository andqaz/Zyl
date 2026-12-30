//! Формирование потоков 7z. Данные пишутся сразу в назначение, в памяти
//! остаются записи каталога и таблицы размеров для заголовка.
use super::*;
use anyhow::Context;
use std::io::{self, BufWriter, Read, Seek, SeekFrom, Write};
use zyl_codecs::{LzWriter, branch};
/// Для уже упакованных ресурсов и непрозрачных двоичных данных
/// дополнительные проходы SDK часто дороже выигрыша от общего словаря.
/// Расширения влияют только на выбор кодера, формат потока одинаков.
fn prefer_solid_sdk(entries: &[ArchiveEntry], level: u32) -> bool {
    const MIN_BYTES: u64 = 256 << 10;
    const PACKED: &[&str] = &[
        "bin", "chm", "zip", "7z", "rar", "xz", "gz", "bz2", "zst", "zyl", "png", "jpg", "jpeg",
        "gif", "webp", "mp3", "mp4", "mkv", "mov", "pdf", "docx", "xlsx", "pptx",
    ];
    if entries.len() < 2 || level < 5 {
        return false;
    }
    let mut total = 0u64;
    let mut packed = 0u64;
    for entry in entries {
        total = total.saturating_add(entry.size);
        if level < 8
            && entry
                .name()
                .rsplit_once('.')
                .is_some_and(|(_, ext)| PACKED.iter().any(|kind| ext.eq_ignore_ascii_case(kind)))
        {
            packed = packed.saturating_add(entry.size);
        }
    }
    total >= MIN_BYTES && packed < total.div_ceil(2)
}

struct Sequence<'a, R> {
    input: &'a mut [R],
    entries: &'a mut [ArchiveEntry],
    at: usize,
    hash: zyl_codecs::crc32::Hasher,
    size: u64,
}
impl<R: Read> Read for Sequence<'_, R> {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        while self.at < self.input.len() {
            let n = self.input[self.at].read(b)?;
            if n != 0 {
                self.size += n as u64;
                self.hash.update(&b[..n]);
                return Ok(n);
            }
            let entry = &mut self.entries[self.at];
            if entry.size != 0 && entry.size != self.size {
                return Err(io::Error::other("7z input changed"));
            }
            entry.size = self.size;
            entry.crc = Some(
                std::mem::replace(&mut self.hash, zyl_codecs::crc32::Hasher::new()).finalize(),
            );
            self.size = 0;
            self.at += 1;
        }
        Ok(0)
    }
}
impl Block {
    fn coder(&mut self, id: &[u8], props: Vec<u8>, size: u64) {
        self.coders.push(Coder {
            id: id.to_vec(),
            props,
            size,
            inputs: if id == BCJ2 { 4 } else { 1 },
            start: 0,
        })
    }
    fn stream(&mut self, size: u64) {
        self.packed.push((
            0,
            Segment {
                size,
                ..Default::default()
            },
        ))
    }
}
/// Независимый блок LZMA2 с данными каталога. До последовательной
/// записи принадлежит одному работнику, не содержит абсолютных смещений.
pub struct PreparedEntry {
    entry: ArchiveEntry,
    block: Block,
    bytes: Vec<u8>,
}

impl PreparedEntry {
    /// Кодирует единственную короткую запись без фильтра и шифрования.
    /// Проверяет размер источника и возвращает ошибки чтения и кодера.
    pub fn encode(entry: ArchiveEntry, input: impl Read, level: u32) -> Result<Self> {
        ensure!((1..65536).contains(&entry.size) && (1..=7).contains(&level));
        Self::prepare(entry, input, level, None)
    }

    /// Кодирует проверенный буфер с теми же словарём и BCJ, что и потоковый
    /// писатель. Ошибки размера, фильтра и кодирования возвращаются вызывающему.
    pub fn encode_buffered(entry: ArchiveEntry, data: Vec<u8>, level: u32) -> Result<Self> {
        ensure!(entry.size == data.len() as u64 && entry.size > 0 && (1..=7).contains(&level));
        let filter = if data.len() >= 65536 {
            Arch::detect(&data[..4096])
        } else {
            None
        };
        Self::prepare(entry, io::Cursor::new(data), level, filter)
    }

    fn prepare(
        entry: ArchiveEntry,
        input: impl Read,
        level: u32,
        filter: Option<Arch>,
    ) -> Result<Self> {
        let dict = entry.size.clamp(4096, 1 << 20).next_power_of_two() as u32;
        let mut writer = ArchiveWriter::new(io::Cursor::new(Vec::new()), level, None)?;
        writer.configure(dict, filter);
        let size = entry.size;
        if level >= 5 && size >= 262144 && filter == Some(Arch::X86) {
            writer.push_branches(vec![entry], vec![input], size)?;
        } else {
            writer.push_archive_entry(entry, Some(input))?;
        }
        Ok(Self {
            entry: writer.files.pop().context("missing 7z entry")?,
            block: writer.blocks.pop().context("missing 7z block")?,
            bytes: writer.out.into_inner(),
        })
    }
}

/// Потоковый построитель архива. Пароль защищает данные и каталог.
pub struct ArchiveWriter<W> {
    out: W,
    files: Vec<ArchiveEntry>,
    blocks: Vec<Block>,
    level: u32,
    ppmd: bool,
    dict: u32,
    filter: Option<Arch>,
    password: Option<Password>,
}
impl<W: Write + Seek> ArchiveWriter<W> {
    /// Выбирает PPMd7 для последующих блоков данных вместо LZMA2.
    pub fn use_ppmd(&mut self) {
        self.ppmd = true;
    }
    /// Резервирует место под сигнатуру и смещение каталога.
    pub fn new(mut out: W, level: u32, password: Option<Password>) -> Result<Self> {
        ensure!(out.stream_position()? == 0 && level <= 9);
        out.write_all(&[0; 32])?;
        Ok(Self {
            out,
            files: vec![],
            blocks: vec![],
            level,
            ppmd: false,
            dict: 1 << 20,
            filter: None,
            password,
        })
    }
    /// Выбирает словарь и фильтр для следующих блоков.
    pub fn configure(&mut self, dict: u32, filter: Option<Arch>) {
        self.dict = dict.clamp(4096, 1 << 20).next_power_of_two();
        self.filter = filter;
    }
    /// Добавляет уже закодированный блок в порядке обхода файлов.
    /// Отклоняет несовместимый режим до первой записи в выходной поток.
    pub fn append_prepared(&mut self, item: PreparedEntry) -> Result<()> {
        ensure!(self.password.is_none() && !self.ppmd && self.level > 0);
        // Временный писатель оставил место для начального заголовка 7z.
        self.out.write_all(&item.bytes[32..])?;
        self.files.push(item.entry);
        self.blocks.push(item.block);
        Ok(())
    }

    /// Добавляет запись вне сплошного блока.
    pub fn push_archive_entry<R: Read>(
        &mut self,
        entry: ArchiveEntry,
        input: Option<R>,
    ) -> Result<&ArchiveEntry> {
        if let Some(r) = input {
            self.push_archive_entries(vec![entry], vec![r])?
        } else {
            ensure!(!entry.has_stream);
            self.files.push(entry)
        }
        Ok(self.files.last().unwrap())
    }
    /// Записывает независимый или сплошной блок.
    pub fn push_archive_entries<R: Read>(
        &mut self,
        entries: Vec<ArchiveEntry>,
        input: Vec<R>,
    ) -> Result<()> {
        self.push(entries, input, None)
    }
    /// Записывает блок с четырьмя входами BCJ2. Не допускает обход шифрования.
    pub fn push_branches<R: Read>(
        &mut self,
        entries: Vec<ArchiveEntry>,
        input: Vec<R>,
        size: u64,
    ) -> Result<()> {
        ensure!(self.password.is_none() && self.level > 0);
        self.push(entries, input, Some(size))
    }
    fn push<R: Read>(
        &mut self,
        mut entries: Vec<ArchiveEntry>,
        mut input: Vec<R>,
        branches: Option<u64>,
    ) -> Result<()> {
        ensure!(
            !entries.is_empty()
                && entries.len() == input.len()
                && entries.iter().all(|e| e.has_stream)
        );
        let solid = prefer_solid_sdk(&entries, self.level);
        let mut src = Sequence {
            input: &mut input,
            entries: &mut entries,
            at: 0,
            hash: zyl_codecs::crc32::Hasher::new(),
            size: 0,
        };
        let mut block = if let Some(size) = branches {
            self.bc_jumps(&mut src, size, solid)?
        } else {
            self.linear(&mut src, solid)?
        };
        block.members = entries.iter().map(|e| (e.size, e.crc)).collect();
        self.blocks.push(block);
        self.files.extend(entries);
        Ok(())
    }
    fn bc_jumps(&mut self, src: impl Read, size: u64, solid: bool) -> Result<Block> {
        let mut block = Block::default();
        let start = self.out.stream_position()?;
        // Основной поток BCJ2 уже отделён от адресов. Для крупных программ
        // используем быстрый поиск SDK, сохраняя прежнюю схему потоков 7z.
        let mut stream = if solid || (self.level == 5 && size >= 1 << 20) {
            LzWriter::solid(&mut self.out, self.level, 4 << 20)
        } else {
            LzWriter::second(&mut self.out, self.level, 1 << 20)
        };
        let parts = zyl_codecs::split_branches(src, &mut stream, size)?;
        let (_, window) = stream.finish_with_window(1 << 20)?;
        block.stream(self.out.stream_position()? - start);
        block.coder(LZMA2, vec![((window.ilog2() - 12) * 2) as u8], parts.main);
        for (i, mut side) in parts.side.into_iter().enumerate() {
            let pos = self.out.stream_position()?;
            if i == 2 {
                io::copy(&mut side, &mut self.out)?;
            } else {
                let mut stream = LzWriter::addresses(&mut self.out, self.level);
                let n = io::copy(&mut side, &mut stream)?;
                stream.finish()?;
                block.coder(LZMA2, vec![16], n);
            }
            block.stream(self.out.stream_position()? - pos);
        }
        block.coder(BCJ2, vec![], size);
        Ok(block)
    }
    fn linear(&mut self, mut src: impl Read, solid: bool) -> Result<Block> {
        let mut block = Block::default();
        let offset = self.out.stream_position()?;
        let (cipher, properties) = match &self.password {
            Some(p) => {
                let (c, props) = aes::Cipher::create(p)?;
                (Some(c), props)
            }
            None => (None, vec![]),
        };
        let mut out = aes::Encrypt::new(BufWriter::new(&mut self.out), cipher);
        const ORDER: u8 = 6;
        const MEMORY: u32 = 8 << 20;
        let mut window = self.dict;
        let size = if self.ppmd {
            zyl_codecs::ppm::encode(&mut src, &mut out, ORDER.into(), MEMORY as usize)?
        } else if self.level == 0 {
            let mut buffered = io::BufReader::with_capacity(256 << 10, &mut src);
            io::copy(&mut buffered, &mut out)?
        } else {
            let mut stream = if solid {
                LzWriter::solid(&mut out, self.level, 4 << 20)
            } else {
                LzWriter::second(&mut out, self.level, self.dict)
            };
            let n = if let Some(arch) = self.filter {
                let mut writer = branch::Writer::new(&mut stream, arch);
                let n = io::copy(&mut src, &mut writer)?;
                writer.finish()?;
                n
            } else {
                io::copy(&mut src, &mut stream)?
            };
            window = stream.finish_with_window(self.dict)?.1;
            n
        };
        let compressed = out.finish()?;
        if self.password.is_some() {
            block.coder(AES, properties, compressed)
        }
        if self.ppmd {
            let mut props = vec![ORDER];
            props.extend(MEMORY.to_le_bytes());
            block.coder(&[3, 4, 1], props, size)
        } else if self.level == 0 {
            block.coder(&[0], vec![], size)
        } else {
            block.coder(LZMA2, vec![((window.ilog2() - 12) * 2) as u8], size);
            if let Some(arch) = self.filter {
                block.coder(filter_id(arch), vec![], size)
            }
        }
        block.stream(self.out.stream_position()? - offset);
        Ok(block)
    }
    /// Завершает заголовок и фиксирует его CRC. При ошибке вызывающий удаляет временный файл.
    pub fn finish(mut self) -> Result<W> {
        let mut catalog = header::catalog(&self.files, &self.blocks);
        ensure!(catalog.len() as u64 <= HEADER_LIMIT);
        if self.password.is_some() || catalog.len() >= 512 {
            self.configure(1 << 20, None);
            self.level = 3;
            self.ppmd = false;
            let offset = self.out.stream_position()? - 32;
            let mut b = self.linear(catalog.as_slice(), false)?;
            b.members.push((
                catalog.len() as u64,
                Some(zyl_codecs::crc32::hash(&catalog)),
            ));
            catalog = header::encoded(b, offset)
        }
        let offset = self.out.stream_position()? - 32;
        self.out.write_all(&catalog)?;
        self.out.seek(SeekFrom::Start(0))?;
        let mut start = offset.to_le_bytes().to_vec();
        start.extend((catalog.len() as u64).to_le_bytes());
        start.extend(zyl_codecs::crc32::hash(&catalog).to_le_bytes());
        self.out.write_all(SIGNATURE)?;
        self.out.write_all(&[0, 4])?;
        self.out
            .write_all(&zyl_codecs::crc32::hash(&start).to_le_bytes())?;
        self.out.write_all(&start)?;
        self.out.seek(SeekFrom::End(0))?;
        self.out.flush()?;
        Ok(self.out)
    }
}
