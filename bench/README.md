# Zyl

[English](#english) · [Русский](#русский) · [Қазақша](#қазақша)

## English

### ZIP · 7z · CLI

**Reports**

- [Updating and extracting ZIP and 7z](archive-io-report.md)
- [LZMA2 compression](lzma2-report.md)
- [Progress window startup](progress-window.md)
- [Core benchmarks on Windows](results.md)
- [ZIP compression on the Zyl source tree](zip-ratio-report.md)
- [ZIP deletion and batch updates](zip-update-report.md)

**Data**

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

### TAR

**Reports**

- [TAR.BZ2 file ordering and memory](tar-bz2-block-order.md)
- [TAR.BZ2 creation and extraction](tar-bz2-mixed.md)
- [TAR.GZ with 2,000 mixed files](tar-gz-mixed.md)
- [TAR.LZ4 with 2,000 mixed files](tar-lz4-mixed.md)
- [TAR.LZ4 size and speed](tar-lz4-size-speed.md)
- [TAR.XZ time and memory](tar-xz-efficiency.md)
- [TAR.XZ creation and extraction](tar-xz-mixed.md)
- [TAR.XZ tuning on mixed files](tar-xz-tuning.md)
- [TAR.ZST extraction with 7-Zip and Explorer](tar-zst-extract-7zip-explorer.md)
- [TAR.ZST extraction memory](tar-zst-extract-memory.md)
- [TAR.ZST first-run memory](tar-zst-first-start.md)
- [TAR.ZST extraction on mixed files](tar-zst-mixed-extract.md)
- [TAR.ZST creation memory](tar-zst-mixed-memory.md)
- [TAR.ZST creation on mixed files](tar-zst-mixed-pack.md)
- [TAR.ZST on Windows x64](tar-zst-windows.md)

**Data**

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

### RAR · CAB

**Reports**

- [CAB extraction memory](cab-extract-memory.md)
- [CAB with 2,000 mixed files](cab-mixed.md)
- [RAR extraction memory](rar-extract-memory.md)
- [Browsing and extracting RAR](rar-read-extract.md)

**Data**

- [cab-extract-memory.json](cab-extract-memory.json)
- [cab-mixed.json](cab-mixed.json)
- [rar-extract-memory.json](rar-extract-memory.json)
- [rar-read-extract.json](rar-read-extract.json)

### GZ · XZ · ZST · BZ2 · LZ4

**Reports**

- [Zstandard and LZ4 extraction pipeline](single_stream/extract-focused-pipeline.md)
- [Individual Zstandard, LZ4 and XZ files](single_stream/extract-results.md)
- [Zstandard and LZ4 extraction](single_stream/extract-zst-lz4.md)
- [Single-file compression](single_stream/results.md)

**Data**

- [single_stream/dll-results.json](single_stream/dll-results.json)
- [single_stream/extract-focused-pipeline.json](single_stream/extract-focused-pipeline.json)
- [single_stream/extract-focused.json](single_stream/extract-focused.json)
- [single_stream/extract-results.json](single_stream/extract-results.json)
- [single_stream/extract-zst-lz4.json](single_stream/extract-zst-lz4.json)
- [single_stream/log-results.json](single_stream/log-results.json)

### ISO · DMG

**Reports**

- [ISO creation with 2,000 files](disk_image/iso-create.md)
- [Uncompressed DMG creation on macOS](disk_image/macos-dmg.md)
- [Disk image benchmarks](disk_image/results.md)
- [Windows 10 ISO extraction](disk_image/windows10-udf.md)

**Data**

- [disk_image/dmg-unicode-manifest.json](disk_image/dmg-unicode-manifest.json)
- [disk_image/iso-create-manifest.json](disk_image/iso-create-manifest.json)
- [disk_image/iso-create.json](disk_image/iso-create.json)
- [disk_image/macos-dmg-results.json](disk_image/macos-dmg-results.json)
- [disk_image/results.json](disk_image/results.json)
- [disk_image/windows10-udf-manifest.json](disk_image/windows10-udf-manifest.json)
- [disk_image/windows10-udf.json](disk_image/windows10-udf.json)

## Русский

### ZIP · 7z · CLI

**Отчёты**

- [Добавление и распаковка ZIP и 7z](archive-io-report.md)
- [Zyl и 7-Zip 26.06 на LZMA2](lzma2-report.md)
- [Запуск окна прогресса из Проводника](progress-window.md)
- [Замеры ядра Zyl на Windows](results.md)
- [ZIP на папке Zyl, Windows x64](zip-ratio-report.md)
- [Удаление и пакетное обновление ZIP в Zyl](zip-update-report.md)

**Данные**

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

### TAR

**Отчёты**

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

**Данные**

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

### RAR · CAB

**Отчёты**

- [Пиковая память при распаковке CAB](cab-extract-memory.md)
- [Microsoft Cabinet на 2 000 смешанных файлах](cab-mixed.md)
- [Распаковка RAR с ограниченной очередью записи](rar-extract-memory.md)
- [Просмотр и распаковка RAR на Windows](rar-read-extract.md)

**Данные**

- [cab-extract-memory.json](cab-extract-memory.json)
- [cab-mixed.json](cab-mixed.json)
- [rar-extract-memory.json](rar-extract-memory.json)
- [rar-read-extract.json](rar-read-extract.json)

### GZ · XZ · ZST · BZ2 · LZ4

**Отчёты**

- [Повторное сравнение распаковки на Windows](single_stream/extract-focused-pipeline.md)
- [Распаковка отдельных Zstandard, LZ4 и XZ в Windows](single_stream/extract-results.md)
- [Распаковка Zstandard и LZ4 на Windows](single_stream/extract-zst-lz4.md)
- [Одиночные сжатые файлы в Zyl](single_stream/results.md)

**Данные**

- [single_stream/dll-results.json](single_stream/dll-results.json)
- [single_stream/extract-focused-pipeline.json](single_stream/extract-focused-pipeline.json)
- [single_stream/extract-focused.json](single_stream/extract-focused.json)
- [single_stream/extract-results.json](single_stream/extract-results.json)
- [single_stream/extract-zst-lz4.json](single_stream/extract-zst-lz4.json)
- [single_stream/log-results.json](single_stream/log-results.json)

### ISO · DMG

**Отчёты**

- [Создание ISO на 2 000 смешанных файлах](disk_image/iso-create.md)
- [Создание несжатого DMG на macOS](disk_image/macos-dmg.md)
- [Образы дисков в Zyl](disk_image/results.md)
- [Извлечение установочного образа Windows 10](disk_image/windows10-udf.md)

**Данные**

- [disk_image/dmg-unicode-manifest.json](disk_image/dmg-unicode-manifest.json)
- [disk_image/iso-create-manifest.json](disk_image/iso-create-manifest.json)
- [disk_image/iso-create.json](disk_image/iso-create.json)
- [disk_image/macos-dmg-results.json](disk_image/macos-dmg-results.json)
- [disk_image/results.json](disk_image/results.json)
- [disk_image/windows10-udf-manifest.json](disk_image/windows10-udf-manifest.json)
- [disk_image/windows10-udf.json](disk_image/windows10-udf.json)

## Қазақша

### ZIP · 7z · CLI

**Есептер**

- [ZIP пен 7z архивтерін жаңарту және ашу](archive-io-report.md)
- [LZMA2 арқылы сығу](lzma2-report.md)
- [Орындалу барысы терезесінің ашылуы](progress-window.md)
- [Windows жүйесіндегі ядро сынақтары](results.md)
- [Zyl бастапқы кодын ZIP пішіміне сығу](zip-ratio-report.md)
- [ZIP ішінен жою және топтық өңдеу](zip-update-report.md)

**Деректер**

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

### TAR

**Есептер**

- [TAR.BZ2 файл реті мен жад шығыны](tar-bz2-block-order.md)
- [TAR.BZ2 жасау және шығару](tar-bz2-mixed.md)
- [2 000 аралас файлдан TAR.GZ жасау](tar-gz-mixed.md)
- [2 000 аралас файлмен TAR.LZ4 сынағы](tar-lz4-mixed.md)
- [TAR.LZ4 көлемі мен жылдамдығы](tar-lz4-size-speed.md)
- [TAR.XZ уақыты мен жад шығыны](tar-xz-efficiency.md)
- [TAR.XZ жасау және шығару](tar-xz-mixed.md)
- [Аралас файлдар үшін TAR.XZ оңтайландыру](tar-xz-tuning.md)
- [TAR.ZST архивін 7-Zip және Жетектеуші арқылы ашу](tar-zst-extract-7zip-explorer.md)
- [TAR.ZST ашу кезіндегі жад шығыны](tar-zst-extract-memory.md)
- [TAR.ZST алғашқы іске қосылғандағы жад шығыны](tar-zst-first-start.md)
- [Аралас файлдары бар TAR.ZST архивін ашу](tar-zst-mixed-extract.md)
- [TAR.ZST жасау кезіндегі жад шығыны](tar-zst-mixed-memory.md)
- [Аралас файлдардан TAR.ZST жасау](tar-zst-mixed-pack.md)
- [Windows x64 жүйесіндегі TAR.ZST](tar-zst-windows.md)

**Деректер**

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

### RAR · CAB

**Есептер**

- [CAB ашу кезіндегі жад шығыны](cab-extract-memory.md)
- [2 000 аралас файлмен CAB сынағы](cab-mixed.md)
- [RAR ашу кезіндегі жад шығыны](rar-extract-memory.md)
- [RAR архивтерін қарау және ашу](rar-read-extract.md)

**Деректер**

- [cab-extract-memory.json](cab-extract-memory.json)
- [cab-mixed.json](cab-mixed.json)
- [rar-extract-memory.json](rar-extract-memory.json)
- [rar-read-extract.json](rar-read-extract.json)

### GZ · XZ · ZST · BZ2 · LZ4

**Есептер**

- [Zstandard және LZ4 арқылы шығару кезеңдері](single_stream/extract-focused-pipeline.md)
- [Жеке Zstandard, LZ4 және XZ файлдарын ашу](single_stream/extract-results.md)
- [Zstandard және LZ4 файлдарын ашу](single_stream/extract-zst-lz4.md)
- [Жеке файлдарды сығу](single_stream/results.md)

**Деректер**

- [single_stream/dll-results.json](single_stream/dll-results.json)
- [single_stream/extract-focused-pipeline.json](single_stream/extract-focused-pipeline.json)
- [single_stream/extract-focused.json](single_stream/extract-focused.json)
- [single_stream/extract-results.json](single_stream/extract-results.json)
- [single_stream/extract-zst-lz4.json](single_stream/extract-zst-lz4.json)
- [single_stream/log-results.json](single_stream/log-results.json)

### ISO · DMG

**Есептер**

- [2 000 файлдан ISO жасау](disk_image/iso-create.md)
- [macOS жүйесінде сығылмаған DMG жасау](disk_image/macos-dmg.md)
- [Диск бейнелерінің сынақтары](disk_image/results.md)
- [Windows 10 ISO бейнесін ашу](disk_image/windows10-udf.md)

**Деректер**

- [disk_image/dmg-unicode-manifest.json](disk_image/dmg-unicode-manifest.json)
- [disk_image/iso-create-manifest.json](disk_image/iso-create-manifest.json)
- [disk_image/iso-create.json](disk_image/iso-create.json)
- [disk_image/macos-dmg-results.json](disk_image/macos-dmg-results.json)
- [disk_image/results.json](disk_image/results.json)
- [disk_image/windows10-udf-manifest.json](disk_image/windows10-udf-manifest.json)
- [disk_image/windows10-udf.json](disk_image/windows10-udf.json)
