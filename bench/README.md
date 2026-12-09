# Benchmark index · Указатель замеров · Өлшемдер көрсеткіші

## ZIP · 7z · CLI

**Reports · Отчёты · Есептер**

- [Добавление и распаковка ZIP и 7z](archive-io-report.md)
- [Zyl и 7-Zip 26.06 на LZMA2](lzma2-report.md)
- [Запуск окна прогресса из Проводника](progress-window.md)
- [Замеры ядра Zyl на Windows](results.md)
- [ZIP на папке Zyl, Windows x64](zip-ratio-report.md)
- [Удаление и пакетное обновление ZIP в Zyl](zip-update-report.md)

**Data · Данные · Деректер**

- [archive-io-results.json](archive-io-results.json)
- [codec-trial-results.json](codec-trial-results.json)
- [codec-trial-tools.json](codec-trial-tools.json)
- [desktop-start.json](desktop-start.json)
- [extract-fixture-7z.json](extract-fixture-7z.json)
- [extract-fixture-zip.json](extract-fixture-zip.json)
- [extract-tools-7z.json](extract-tools-7z.json)
- [extract-tools-zip.json](extract-tools-zip.json)
- [lzma2-large-results.json](lzma2-large-results.json)
- [lzma2-results.json](lzma2-results.json)
- [progress-win32.json](progress-win32.json)
- [progress-winui.json](progress-winui.json)
- [selected-zip-reads.json](selected-zip-reads.json)
- [windows-results.json](windows-results.json)
- [zip-live-directory.json](zip-live-directory.json)
- [zip-pack-program.json](zip-pack-program.json)
- [zip-pack-snapshot.json](zip-pack-snapshot.json)
- [zip-pack-source.json](zip-pack-source.json)
- [zip-pack-windows.json](zip-pack-windows.json)
- [zip-ratio-results.json](zip-ratio-results.json)
- [zip-update-modes.json](zip-update-modes.json)
- [zip-windows-103.json](zip-windows-103.json)
- [zip64-update-modes.json](zip64-update-modes.json)

## TAR

**Reports · Отчёты · Есептер**

- [TAR.BZ2. Подбор порядка файлов и расход памяти](tar-bz2-block-order.md)
- [Создание и распаковка TAR.BZ2](tar-bz2-mixed.md)
- [TAR.GZ на 2 000 смешанных файлах](tar-gz-mixed.md)
- [TAR.LZ4 на 2 000 смешанных файлах](tar-lz4-mixed.md)
- [TAR.LZ4. Размер архива и скорость](tar-lz4-size-speed.md)
- [TAR.XZ. Время и память без изменения выходного потока](tar-xz-efficiency.md)
- [Создание и распаковка TAR.XZ на Windows](tar-xz-mixed.md)
- [Оптимизация TAR.XZ на смешанных файлах](tar-xz-tuning.md)
- [Распаковка TAR.ZST в Zyl, 7-Zip и Проводнике Windows](tar-zst-extract-7zip-explorer.md)
- [Рабочий набор при распаковке TAR.ZST](tar-zst-extract-memory.md)
- [Первый запуск при создании TAR.ZST в Windows](tar-zst-first-start.md)
- [Распаковка TAR.ZST на смешанном наборе](tar-zst-mixed-extract.md)
- [TAR.ZST — память при создании архива](tar-zst-mixed-memory.md)
- [Создание TAR.ZST на смешанном наборе](tar-zst-mixed-pack.md)
- [Создание и распаковка TAR.ZST на Windows x64](tar-zst-windows.md)

**Data · Данные · Деректер**

- [tar-bz2-block-order.json](tar-bz2-block-order.json)
- [tar-bz2-mixed.json](tar-bz2-mixed.json)
- [tar-gz-mixed.json](tar-gz-mixed.json)
- [tar-lz4-mixed.json](tar-lz4-mixed.json)
- [tar-lz4-seven.json](tar-lz4-seven.json)
- [tar-lz4-size-speed.json](tar-lz4-size-speed.json)
- [tar-xz-efficiency.json](tar-xz-efficiency.json)
- [tar-xz-mixed.json](tar-xz-mixed.json)
- [tar-xz-tuning.json](tar-xz-tuning.json)
- [tar-zst-extract-7zip-explorer.json](tar-zst-extract-7zip-explorer.json)
- [tar-zst-extract-memory.json](tar-zst-extract-memory.json)
- [tar-zst-first-start.json](tar-zst-first-start.json)
- [tar-zst-mixed-extract.json](tar-zst-mixed-extract.json)
- [tar-zst-mixed-memory.json](tar-zst-mixed-memory.json)
- [tar-zst-mixed-pack.json](tar-zst-mixed-pack.json)
- [tar-zst-windows.json](tar-zst-windows.json)

## RAR · CAB

**Reports · Отчёты · Есептер**

- [Пиковая память при распаковке CAB](cab-extract-memory.md)
- [Microsoft Cabinet на 2 000 смешанных файлах](cab-mixed.md)
- [Распаковка RAR с ограниченной очередью записи](rar-extract-memory.md)
- [Просмотр и распаковка RAR на Windows](rar-read-extract.md)

**Data · Данные · Деректер**

- [cab-extract-memory.json](cab-extract-memory.json)
- [cab-mixed.json](cab-mixed.json)
- [rar-extract-memory.json](rar-extract-memory.json)
- [rar-read-extract.json](rar-read-extract.json)

## GZ · XZ · ZST · BZ2 · LZ4

**Reports · Отчёты · Есептер**

- [Повторное сравнение распаковки на Windows](single_stream/extract-focused-pipeline.md)
- [Распаковка отдельных Zstandard, LZ4 и XZ в Windows](single_stream/extract-results.md)
- [Распаковка Zstandard и LZ4 на Windows](single_stream/extract-zst-lz4.md)
- [Одиночные сжатые файлы в Zyl](single_stream/results.md)

**Data · Данные · Деректер**

- [single_stream/dll-results.json](single_stream/dll-results.json)
- [single_stream/extract-focused-pipeline.json](single_stream/extract-focused-pipeline.json)
- [single_stream/extract-focused.json](single_stream/extract-focused.json)
- [single_stream/extract-results.json](single_stream/extract-results.json)
- [single_stream/extract-zst-lz4.json](single_stream/extract-zst-lz4.json)
- [single_stream/log-results.json](single_stream/log-results.json)

## ISO · DMG

**Reports · Отчёты · Есептер**

- [Создание ISO на 2 000 смешанных файлах](disk_image/iso-create.md)
- [Создание несжатого DMG на macOS](disk_image/macos-dmg.md)
- [Образы дисков в Zyl](disk_image/results.md)
- [Извлечение установочного образа Windows 10](disk_image/windows10-udf.md)

**Data · Данные · Деректер**

- [disk_image/dmg-unicode-manifest.json](disk_image/dmg-unicode-manifest.json)
- [disk_image/iso-create-manifest.json](disk_image/iso-create-manifest.json)
- [disk_image/iso-create.json](disk_image/iso-create.json)
- [disk_image/macos-dmg-results.json](disk_image/macos-dmg-results.json)
- [disk_image/results.json](disk_image/results.json)
- [disk_image/windows10-udf-manifest.json](disk_image/windows10-udf-manifest.json)
- [disk_image/windows10-udf.json](disk_image/windows10-udf.json)

