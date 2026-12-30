//! Пакетное чтение независимых блоков 7z. Вход читается последовательно,
//! декодеры работают с локальными буферами, выдача идёт в порядке каталога.
use super::*;
use anyhow::Context;
use rayon::prelude::*;
use std::io::{self, Read, Seek, SeekFrom};

const MAX_ENTRY: u64 = 8 << 20;
const MAX_BATCH: u64 = 32 << 20;
const MAX_FILES: usize = 128;

fn eligible(b: &Block) -> bool {
    b.members.len() == 1
        && b.members[0].0 == b.size()
        && b.size() <= MAX_ENTRY
        && (1..=4).contains(&b.coders.len())
        && (1..=4).contains(&b.packed.len())
        && b.coders.iter().all(|c| {
            c.size <= MAX_ENTRY
                && match c.id.as_slice() {
                    LZMA2 => matches!(c.props.as_slice(), [0..=16]),
                    BCJ2 | [0] | [3, 3, 1, 3] | [10] => true,
                    _ => false,
                }
        })
        && b.packed
            .iter()
            .try_fold(MAX_ENTRY, |left, (_, s)| left.checked_sub(s.size))
            .is_some()
}

struct Buffered {
    block: Block,
    packed: Vec<u8>,
}

impl Buffered {
    fn read(input: &mut (impl Read + Seek), b: &Block) -> Result<Self> {
        let mut block = b.clone();
        let mut packed = vec![0; b.packed.iter().map(|(_, s)| s.size as usize).sum()];
        let mut offset = 0;
        for (_, segment) in &mut block.packed {
            input.seek(SeekFrom::Start(segment.offset))?;
            segment.offset = offset as u64;
            let next = offset + segment.size as usize;
            input.read_exact(&mut packed[offset..next])?;
            offset = next;
        }
        Ok(Self { block, packed })
    }

    fn decode(self) -> Result<Vec<u8>> {
        let mut input = io::Cursor::new(self.packed);
        let password = Password::empty();
        let mut body = decode::stream(&mut input, &self.block, &password)?;
        let mut data = vec![0; self.block.size() as usize];
        body.read_exact(&mut data)?;
        ensure!(body.read(&mut [0])? == 0, "extra 7z data");
        let crc = zyl_codecs::crc32::hash(&data);
        checksum(self.block.crc, crc)?;
        checksum(self.block.members[0].1, crc)?;
        Ok(data)
    }
}

/// Выбирает ограниченные группы только для независимых потоков с малым словарём.
pub(super) fn supported(blocks: &[Block]) -> bool {
    blocks.len() >= 8 && blocks.iter().all(eligible) && rayon::current_num_threads() > 1
}

/// Восстанавливает только заранее проверенные группы. Ошибки CRC и записи
/// останавливают выдачу, вызывающий отменяет публикацию рабочего каталога.
pub(super) fn extract(
    input: &mut (impl Read + Seek),
    archive: &Archive,
    mut callback: impl FnMut(&ArchiveEntry, &mut dyn Read) -> io::Result<bool>,
) -> Result<()> {
    let mut files = archive.files.iter();
    let mut blocks = archive.blocks.as_slice();
    while !blocks.is_empty() {
        let mut batch = Vec::new();
        let mut bytes = 0;
        for b in blocks.iter().take(MAX_FILES) {
            bytes += b.size() + b.packed.iter().map(|(_, s)| s.size).sum::<u64>();
            if bytes > MAX_BATCH {
                break;
            }
            batch.push(Buffered::read(input, b)?);
        }
        ensure!(!batch.is_empty());
        blocks = &blocks[batch.len()..];
        let decoded: Vec<_> = batch.into_par_iter().map(Buffered::decode).collect();
        for item in decoded {
            let data = item?;
            loop {
                let entry = files.next().context("missing 7z entry")?;
                if entry.has_stream {
                    ensure!(entry.size == data.len() as u64);
                    if !callback(entry, &mut data.as_slice())? {
                        return Ok(());
                    }
                    break;
                }
                if !callback(entry, &mut io::empty())? {
                    return Ok(());
                }
            }
        }
    }
    for entry in files {
        ensure!(!entry.has_stream);
        if !callback(entry, &mut io::empty())? {
            break;
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Cursor;

    #[test]
    fn ordered_batches_check_crc_before_delivery() -> Result<()> {
        let mut writer = ArchiveWriter::new(Cursor::new(Vec::new()), 5, None)?;
        let mut expected = Vec::new();
        for index in 0..=MAX_FILES {
            if index % 64 == 0 {
                let name = format!("empty-{index}");
                writer.push_archive_entry::<io::Empty>(
                    ArchiveEntry {
                        name: name.clone(),
                        ..Default::default()
                    },
                    None,
                )?;
                expected.push((name, Vec::new()));
            }
            let name = format!("file-{index}");
            let data = vec![index as u8; 65536 + index];
            let mut entry = ArchiveEntry::new_file(&name);
            entry.size = data.len() as u64;
            writer.append_prepared(PreparedEntry::encode_buffered(entry, data.clone(), 5)?)?;
            expected.push((name, data));
        }
        let mut input = writer.finish()?;
        let mut reader = ArchiveReader::new(input.clone(), Password::empty())?;
        let mut actual = Vec::new();
        let mut collect = |entry: &ArchiveEntry, body: &mut dyn Read| {
            let mut bytes = Vec::new();
            body.read_to_end(&mut bytes)?;
            actual.push((entry.name.clone(), bytes));
            Ok(true)
        };
        reader.for_each_entries(&mut collect)?;
        assert_eq!(actual, expected);
        let archive = reader.archive();
        assert!(archive.blocks.iter().all(eligible));
        let mut count = 0;
        extract(&mut input, archive, |entry, body| {
            let mut bytes = Vec::new();
            body.read_to_end(&mut bytes)?;
            assert_eq!(expected[count], (entry.name.clone(), bytes));
            count += 1;
            Ok(true)
        })?;
        assert_eq!(count, expected.len());
        let offset = archive.blocks[0].packed[0].1.offset as usize;
        input.get_mut()[offset] ^= 0x80;
        assert!(
            extract(&mut input, archive, |_, _| panic!(
                "corrupt block delivered"
            ))
            .is_err()
        );
        Ok(())
    }
}
