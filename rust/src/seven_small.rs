//! Конвейер небольших 7z для малых конфигураций Windows.
//! Поток, запускающий защиту временного каталога, сам записывает файлы.
//! Читатель не ждёт открытия каталога и остаётся ответственным за CRC.
use crate::containers::{Sink, seven_entry};
use anyhow::{Result, ensure};
use seven::{ArchiveEntry, ArchiveReader};
use std::{fs::File, io, path::Path, sync::mpsc, thread};

// Один писатель обслуживает и большие списки мелких файлов без второй
// очереди. Объём декодированных данных по-прежнему ограничен четырьмя МиБ.
const MAX_ENTRIES: usize = 2048;
const MAX_BYTES: u64 = 4 << 20;

/// Выбирает конвейер только для ограниченного дерева. Для крупных заданий
/// сохраняется потоковая запись без буферизации целых файлов.
pub(super) fn eligible(files: &[ArchiveEntry]) -> bool {
    (2..=MAX_ENTRIES).contains(&files.len())
        && files.iter().all(|e| e.name().len() <= 4096)
        && files
            .iter()
            .try_fold(MAX_BYTES, |left, e| left.checked_sub(e.size()))
            .is_some()
        && crate::classic_output::available_cpus() <= 2
}

/// Создаёт защищённое дерево в родительской папке назначения. Возвращает
/// ошибку чтения, записи или проверки без публикации частичного результата.
pub(super) fn extract(
    archive: &mut ArchiveReader<File>,
    dir: &Path,
    list: bool,
    smart: bool,
    wrap: bool,
) -> Result<()> {
    let parent = crate::parent(dir)?;
    let count = archive.archive().files.len();
    thread::scope(|scope| {
        // Ёмкость равна числу проверенных записей. Последнее сообщение
        // разрешает закончить обработку ссылок только после проверки блока.
        let (tx, rx) = mpsc::sync_channel::<Option<(ArchiveEntry, Vec<u8>)>>(count);
        let writer = thread::Builder::new()
            .name("7z-output".into())
            .spawn_scoped(scope, move || -> Result<()> {
                let workspace = crate::workspace::windows::start(parent)?;
                let stage = tempfile::tempdir_in(workspace.path())?;
                let mut sink = Sink::new(Some(stage.path()), list);
                for message in rx {
                    let Some((entry, bytes)) = message else {
                        sink.finish()?;
                        let path = crate::publish::directory(stage.path(), dir, smart, wrap)?;
                        if smart {
                            println!("OUTPUT {}", path.display());
                        }
                        return Ok(());
                    };
                    // Декодер уже передал целую запись. Сохраняем проверку
                    // имени и лимита Sink, не копируя данные во второй буфер.
                    if !list
                        && !entry.is_directory()
                        && !entry.is_anti_item()
                        && !(entry.has_windows_attributes && entry.windows_attributes >> 28 == 0xa)
                    {
                        sink.write_file_slice(
                            entry.name(),
                            crate::member_meta::MemberMeta::seven(&entry),
                            &bytes,
                        )?;
                    } else {
                        seven_entry(&mut sink, &entry, &mut bytes.as_slice())?;
                    }
                }
                Ok(())
            })?;
        let decoded = archive.for_each_entries(|entry, input| {
            crate::control::checkpoint().map_err(io::Error::other)?;
            let mut bytes = vec![0; entry.size() as usize];
            input.read_exact(&mut bytes)?;
            if input.read(&mut [0])? != 0 {
                return Err(io::Error::other("invalid 7z size"));
            }
            tx.send(Some((entry.clone(), bytes)))
                .map_err(|_| io::ErrorKind::BrokenPipe)?;
            Ok(true)
        });
        let finished = decoded.is_ok() && tx.send(None).is_ok();
        drop(tx);
        writer
            .join()
            .map_err(|_| io::Error::other("7z output thread failed"))??;
        decoded?;
        ensure!(finished, "7z output stopped");
        Ok(())
    })
}
