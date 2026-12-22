//! Чтение одиночных CAB 1.3. Сначала проверяет таблицы CFFOLDER и CFFILE,
//! затем последовательно декодирует блоки CFDATA с общим окном MSZIP.
use super::{BLOCK, checksum};
use crate::{containers::Sink, member_meta::MemberMeta, viewer::Row};
use anyhow::{Context, Result, ensure};
use byteorder::{LittleEndian as Le, ReadBytesExt};
use std::{
    collections::HashSet,
    fs::File,
    io::{self, BufRead, BufReader, Read, Seek, SeekFrom, Write},
    path::Path,
};

struct Folder {
    start: u64,
    count: u16,
    compressed: bool,
}
struct Member {
    row: Row,
    group: usize,
    offset: u64,
    meta: MemberMeta,
}
pub(crate) struct Cabinet {
    file: File,
    folders: Vec<Folder>,
    members: Vec<Member>,
    end: u64,
}

impl Cabinet {
    /// Возвращает None для многотомных и нестандартных профилей CAB.
    pub(crate) fn open(path: &Path) -> Result<Option<Self>> {
        let mut input = BufReader::new(File::open(path)?);
        let mut magic = [0; 4];
        input.read_exact(&mut magic)?;
        if &magic != b"MSCF" {
            return Ok(None);
        }
        input.seek_relative(4)?;
        let end = u64::from(input.read_u32::<Le>()?);
        ensure!(end <= input.get_ref().metadata()?.len(), "truncated CAB");
        input.seek_relative(4)?;
        let table = u64::from(input.read_u32::<Le>()?);
        input.seek_relative(4)?;
        if input.read_u16::<Le>()? != 0x0103 {
            return Ok(None);
        }
        let groups = input.read_u16::<Le>()?;
        let files = input.read_u16::<Le>()?;
        if input.read_u16::<Le>()? != 0 {
            return Ok(None);
        }
        input.seek_relative(4)?;
        ensure!(table >= 36 + 8 * u64::from(groups) && table <= end);
        let mut folders = Vec::new();
        let mut limit = end;
        for _ in 0..groups {
            let start = u64::from(input.read_u32::<Le>()?);
            let count = input.read_u16::<Le>()?;
            let method = input.read_u16::<Le>()?;
            if method > 1 {
                return Ok(None);
            }
            ensure!(start >= table && start <= end);
            limit = limit.min(start);
            folders.push(Folder {
                start,
                count,
                compressed: method == 1,
            });
        }
        input.seek(SeekFrom::Start(table))?;
        let mut members = Vec::new();
        let mut seen = HashSet::new();
        let mut lengths = vec![0; groups as usize];
        let mut budget = 128usize << 20;
        for _ in 0..files {
            let size = u64::from(input.read_u32::<Le>()?);
            let offset = u64::from(input.read_u32::<Le>()?);
            let group = usize::from(input.read_u16::<Le>()?);
            let date = input.read_u16::<Le>()?;
            let clock = input.read_u16::<Le>()?;
            let flags = input.read_u16::<Le>()?;
            let mut bytes = Vec::new();
            (&mut input).take(65536).read_until(0, &mut bytes)?;
            ensure!(bytes.pop() == Some(0) && input.stream_position()? <= limit);
            budget = budget.checked_sub(bytes.len()).context("CAB name limit")?;
            if flags & 128 == 0 && !bytes.is_ascii() {
                return Ok(None);
            }
            let name = String::from_utf8(bytes)?.replace('\\', "/");
            for part in name.split('/') {
                crate::validate(part)?
            }
            ensure!(seen.insert(name.clone()), "duplicate CAB entry");
            let folder = folders.get(group).context("invalid CAB group")?;
            ensure!(
                offset >= lengths[group] && offset + size <= u64::from(folder.count) * BLOCK as u64
            );
            lengths[group] = offset + size;
            let day = if date == 0 {
                0
            } else {
                (1980 + u32::from(date >> 9)) * 10000
                    + u32::from((date >> 5) & 15) * 100
                    + u32::from(date & 31)
            };
            let meta = MemberMeta::zip(zip::DateTime::try_from_msdos(date, clock).ok(), None);
            members.push(Member {
                row: Row {
                    name,
                    size,
                    directory: false,
                    encrypted: false,
                    day,
                },
                group,
                offset,
                meta,
            });
        }
        members.sort_by_key(|m| (m.group, m.offset));
        Ok(Some(Self {
            file: input.into_inner(),
            folders,
            members,
            end,
        }))
    }
    pub(crate) fn rows(self) -> Vec<Row> {
        self.members.into_iter().map(|m| m.row).collect()
    }
    pub(crate) fn visit(
        mut self,
        sink: &mut Sink,
        mut selected: Option<(&str, &mut dyn Write)>,
    ) -> Result<()> {
        #[cfg(target_os = "linux")]
        if self.members.len() >= 64 && self.folders.iter().any(|f| f.compressed) {
            sink.pipeline();
        }
        let mut members = self.members.iter().peekable();
        for (index, folder) in self.folders.iter().enumerate() {
            self.file.seek(SeekFrom::Start(folder.start))?;
            let mut blocks = Blocks {
                file: BufReader::with_capacity(128 << 10, &mut self.file),
                compressed: folder.compressed,
                left: folder.count,
                end: self.end - folder.start,
                decoded: Vec::with_capacity(BLOCK),
                encoded: Vec::with_capacity(2 * BLOCK + 16),
                pos: 0,
            };
            let mut position = 0;
            while let Some(m) = members.next_if(|m| m.group == index) {
                let row = &m.row;
                let gap = m.offset - position;
                ensure!(io::copy(&mut (&mut blocks).take(gap), &mut io::sink())? == gap);
                let mut data = (&mut blocks).take(row.size);
                if let Some((key, out)) = &mut selected {
                    if *key == row.name {
                        ensure!(io::copy(&mut data, out)? == row.size);
                        return Ok(());
                    }
                    ensure!(io::copy(&mut data, &mut io::sink())? == row.size);
                } else {
                    sink.entry(&row.name, false, row.size, m.meta, &mut data)?;
                }
                position = m.offset + row.size;
            }
            ensure!(
                blocks.left == 0 && blocks.pos == blocks.decoded.len(),
                "unused CAB data"
            );
        }
        ensure!(selected.is_none(), "missing member");
        Ok(())
    }
}
struct Blocks<'a> {
    file: BufReader<&'a mut File>,
    compressed: bool,
    left: u16,
    end: u64,
    decoded: Vec<u8>,
    encoded: Vec<u8>,
    pos: usize,
}
impl Blocks<'_> {
    fn advance(&mut self) -> Result<()> {
        crate::control::checkpoint()?;
        let expected = self.file.read_u32::<Le>()?;
        let lengths = self.file.read_u32::<Le>()?;
        let packed = lengths as u16 as usize;
        let raw = (lengths >> 16) as usize;
        ensure!((1..=BLOCK).contains(&raw) && 8 + packed as u64 <= self.end);
        self.end -= 8 + packed as u64;
        self.encoded.resize(packed, 0);
        self.file.read_exact(&mut self.encoded)?;
        let data = &self.encoded;
        ensure!(
            expected == 0 || checksum(data, lengths) == expected,
            "CAB checksum mismatch"
        );
        if !self.compressed {
            std::mem::swap(&mut self.decoded, &mut self.encoded);
        } else {
            ensure!(data.starts_with(b"CK"), "missing MSZIP signature");
            if data.len() == raw + 7
                && data[2] == 1
                && data[3..5] == (raw as u16).to_le_bytes()
                && data[5..7] == (!(raw as u16)).to_le_bytes()
            {
                self.decoded.clear();
                self.decoded.extend_from_slice(&data[7..]);
            } else {
                self.decoded = crate::codecs::mszip(&data[2..], &self.decoded, raw)?;
            }
        }
        ensure!(
            self.decoded.len() == raw && (self.left == 1 || raw == BLOCK),
            "invalid CAB block size"
        );
        self.pos = 0;
        self.left -= 1;
        Ok(())
    }
}
impl Read for Blocks<'_> {
    fn read(&mut self, output: &mut [u8]) -> io::Result<usize> {
        if output.is_empty() {
            return Ok(0);
        }
        if self.pos == self.decoded.len() && self.left != 0 {
            self.advance().map_err(io::Error::other)?
        }
        let n = (&self.decoded[self.pos..]).read(output)?;
        self.pos += n;
        Ok(n)
    }
}
