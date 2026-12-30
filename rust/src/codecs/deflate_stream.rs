//! Потоковый DEFLATE для крупных записей ZIP. Чтение, CRC и запись идут
//! в исходном порядке, работники Rayon получают только данные своего блока
//! и последние 32 КиБ истории. AES и заголовки остаются в контейнере.
use crate::{Compression, crc32::Hasher, write::DeflateEncoder};
use flate2::{Compress, FlushCompress, Status};
use std::{
    cell::Cell,
    collections::VecDeque,
    io::{self, Read, Write},
    sync::{Arc, mpsc},
};

const BLOCK: usize = 1 << 20;
const HISTORY: usize = 32 << 10;
const MAX_PENDING: usize = 48;

// После сброса переиспользуются только таблицы кодека, каждый блок
// получает словарь исключительно из текущей записи.
thread_local! {
    static ENCODER: Cell<Option<(u32, Compress)>> = const { Cell::new(None) };
}

/// Кодирует фрагмент без обёртки zlib. Sync завершает блок на границе
/// байта, но не закрывает поток. Только последний фрагмент ставит BFINAL.
fn encode(data: &[u8], history: &[u8], level: u32, last: bool) -> io::Result<Vec<u8>> {
    crate::checkpoint()?;
    let mut codec = match ENCODER.take() {
        Some((old, mut codec)) if old == level => {
            codec.reset();
            codec
        }
        _ => Compress::new(flate2::Compression::new(level), false),
    };
    if !history.is_empty() {
        codec.set_dictionary(history).map_err(io::Error::other)?;
    }
    let before = codec.total_in();
    // Больше места, чем для серии Stored, выделять бессмысленно.
    let stored_size = data.len() + 5 * data.len().div_ceil(u16::MAX as usize);
    let mut output = Vec::with_capacity(stored_size.max(1024));
    let flush = if last {
        FlushCompress::Finish
    } else {
        FlushCompress::Sync
    };
    let status = codec
        .compress_vec(data, &mut output, flush)
        .map_err(io::Error::other)?;
    if output.len() >= stored_size {
        // Предыдущий Sync уже выровнял поток по байту. При замене
        // несжимаемого фрагмента история следующего блока не меняется.
        output.clear();
        let mut chunks = data.chunks(u16::MAX as usize);
        while let Some(part) = chunks.next() {
            let n = part.len() as u16;
            output.push(u8::from(last && chunks.len() == 0));
            output.extend(n.to_le_bytes());
            output.extend((!n).to_le_bytes());
            output.extend_from_slice(part);
        }
        return Ok(output);
    }
    if codec.total_in() - before != data.len() as u64
        || (last && status != Status::StreamEnd)
        || (!last && (status != Status::Ok || output.len() == output.capacity()))
    {
        return Err(io::Error::other("incomplete ZIP deflate block"));
    }
    ENCODER.set(Some((level, codec)));
    Ok(output)
}

struct Pending {
    result: mpsc::Receiver<io::Result<Vec<u8>>>,
    copies: usize,
}

fn write_next(queue: &mut VecDeque<Pending>, out: &mut impl Write) -> io::Result<()> {
    let next = queue.pop_front().expect("nonempty ZIP queue");
    let packed = next.result.recv().map_err(io::Error::other)??;
    for _ in 0..next.copies {
        crate::checkpoint()?;
        out.write_all(&packed)?;
    }
    Ok(())
}

/// Сжимает ровно size байтов и обновляет CRC несжатого потока.
/// При неполном чтении, отмене или ошибке записи архив нужно отбросить.
pub fn parallel_zip(
    input: &mut impl Read,
    out: &mut impl Write,
    mut size: u64,
    level: Compression,
    hash: &mut Hasher,
) -> io::Result<()> {
    let workers = rayon::current_num_threads();
    // Ожидание очереди изнутри самого пула может заблокировать всех работников.
    if workers < 2 || rayon::current_thread_index().is_some() || size == 0 {
        let mut writer = DeflateEncoder::new(out, level);
        let mut buffer = vec![0; BLOCK];
        while size != 0 {
            let n = size.min(BLOCK as u64) as usize;
            input.read_exact(&mut buffer[..n])?;
            hash.update(&buffer[..n]);
            writer.write_all(&buffer[..n])?;
            size -= n as u64;
        }
        writer.finish()?;
        return Ok(());
    }
    let limit = (workers * 2).min(MAX_PENDING);
    // Освобождённые входные блоки можно заполнять ещё до записи результата.
    let (recycle, available) = mpsc::sync_channel::<Vec<u8>>(workers.min(8));
    rayon::in_place_scope_fifo(|scope| {
        let mut pending = VecDeque::with_capacity(limit);
        let mut history = Vec::new();
        let mut reusable: Option<Arc<Vec<u8>>> = None;
        while size != 0 {
            crate::checkpoint()?;
            if pending.len() == limit {
                write_next(&mut pending, out)?;
            }
            let n = size.min(BLOCK as u64) as usize;
            let mut data = available
                .try_recv()
                .unwrap_or_else(|_| Vec::with_capacity(n + 1));
            data.clear();
            if input.take(n as u64).read_to_end(&mut data)? != n {
                return Err(io::ErrorKind::UnexpectedEof.into());
            }
            hash.update(&data);
            size -= n as u64;
            let last = size == 0;
            // Только полный Sync-блок, чей входной словарь совпал с его
            // хвостом, можно повторить без смены истории. Финальный блок
            // всегда кодируем отдельно, поскольку у него другой BFINAL.
            if !last && reusable.as_deref().is_some_and(|old| old == &data) {
                pending.back_mut().expect("previous Sync block").copies += 1;
                let _ = recycle.try_send(data);
                continue;
            }
            reusable = None;
            let previous = std::mem::take(&mut history);
            if !last {
                history = data[BLOCK - HISTORY..].to_vec();
            }
            let (tx, rx) = mpsc::channel();
            pending.push_back(Pending {
                result: rx,
                copies: 1,
            });
            let recycle = recycle.clone();
            let data = Arc::new(data);
            if !last && previous == history {
                reusable = Some(data.clone());
            }
            scope.spawn_fifo(move |_| {
                let packed = encode(&data, &previous, level.level(), last);
                if let Ok(data) = Arc::try_unwrap(data) {
                    let _ = recycle.try_send(data);
                }
                let _ = tx.send(packed);
            });
        }
        while !pending.is_empty() {
            write_next(&mut pending, out)?;
        }
        Ok(())
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn repeated_sync_preserves_history_and_final_bit() -> io::Result<()> {
        let mut input = vec![17; BLOCK * 7 + 15];
        input[BLOCK * 4 + 16] = 18;
        let mut expected = Vec::new();
        let mut history = &[][..];
        for chunk in input.chunks(BLOCK) {
            expected.extend(encode(chunk, history, 5, chunk.len() != BLOCK)?);
            if chunk.len() == BLOCK {
                history = &chunk[BLOCK - HISTORY..];
            }
        }
        let mut stream = Vec::new();
        let mut hash = Hasher::new();
        if rayon::current_num_threads() > 1 {
            parallel_zip(
                &mut &input[..],
                &mut stream,
                input.len() as u64,
                Compression::new(5),
                &mut hash,
            )?;
            assert_eq!(stream, expected);
            assert_eq!(hash.finalize(), crate::crc32::hash(&input));
        }
        Ok(())
    }
}
