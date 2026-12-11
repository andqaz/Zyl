# Zyl 1.3.1

[English](#english) · [Русский](#русский) · [Қазақша](#қазақша)

## English

Zyl is a free, open-source file archiver for Windows, macOS and Linux, released under the MIT license. It creates and extracts archives, compresses individual files, and opens disk images for selective extraction. Its native desktop interface and command-line tool share the same Go archive engine.

Windows screenshots: [Start window](docs/screenshots/en/01-welcome.png) · [Archive contents](docs/screenshots/en/02-project-archive.png) · [Creating an archive](docs/screenshots/en/03-creating-archive.png)

### Archive engine

- **ZIP and 7z.** Zyl uses Deflate for ZIP and LZMA2 for 7z. The ZIP encoder can compress separate files in parallel or split a large file into blocks, then write the blocks in order as a single ZIP entry.
- **Archive editing.** Additions, renames and deletions in ZIP and 7z can be committed in one save. For older ZIP files, Zyl detects the filename encoding and uses it for both browsing and extraction.
- **Desktop integration.** The Win32, AppKit and GTK interfaces integrate with File Explorer, Finder and Nautilus respectively. Background updates are checked at most once every 24 hours and take effect after active work finishes.

### Supported formats

- Create and extract archives and disk images: ZIP, 7z, TAR, TAR.GZ, TAR.XZ, TAR.ZST, TAR.BZ2, TAR.LZ4, CAB, ISO, DMG.
- Compress and decompress a single file: GZ, XZ, ZST, BZ2, LZ4.
- Short TAR extensions: .tgz, .txz, .tbz and .tbz2.
- Browse and extract RAR archives. ZIP and 7z also support editing entries and saving several changes at once.

### Performance

On Windows x64, Zyl created a ZIP from 100,000 mixed files in **3.937 s** and extracted it in **33.991 s**. On the same input, 7-Zip 26.06 took 4.781 s to create a ZIP and 80.286 s to extract the same archive. [Method, archive sizes and SHA-256 verification](bench/zip-mixed-131.md).

| Format | Operation | Zyl | 7-Zip 26.06 | Windows File Explorer | Input |
| --- | --- | ---: | ---: | ---: | --- |
| [TAR.BZ2](bench/tar-bz2-block-order.md) | Create | 3.449 s | 4.871 s | — | 2,000 files |
| [TAR.BZ2](bench/tar-bz2-block-order.md) | Extract | 2.101 s | 2.603 s | — | 2,000 files |
| [TAR.ZST](bench/tar-zst-extract-7zip-explorer.md) | Extract | 0.491 s | 0.923 s | 0.800 s | 2,000 files |
| [TAR.GZ](bench/tar-gz-mixed.md) | Extract | 0.587 s | 0.943 s | 0.867 s | 2,000 files |
| [ISO (mixed files)](bench/disk_image/results.md) | Extract | 1.789 s | 3.331 s | 6.257 s | 2,000 files |
| [ISO / UDF](bench/disk_image/windows10-udf.md) | Extract | 24.623 s | 35.874 s | — | 908 files |

Times are medians from eight runs per tool. A dash means Explorer was not timed in that series. For TAR archives, Explorer timing starts at confirmation in the Extract All wizard. For the mixed ISO, it measures copying from the mounted image and excludes mounting time.

![Median time to create and extract TAR.BZ2](bench/tar-bz2-time.png)

With TAR.BZ2, both programs used the same BZip2 encoder and settings. Zyl looks ahead up to 64 file headers in each directory and chooses the next file to fit the space left in the compression block. Up to four workers pre-read small files while larger ones stream through. On this mixed folder the resulting archive was 91,873,253 bytes, compared with 96,573,481 bytes for 7-Zip. Compression used more memory (61.49 vs 55.07 MiB). Extraction uses two writers for this format. In a separate solid RAR test Zyl finished sooner (0.907 vs 1.153 s) but used more memory there too.

![Peak working set during RAR extraction](bench/rar-memory.png)

The table gives median seconds from eight Windows x64 runs per tool during development. Each run used a fresh input copy prepared with unbuffered I/O. SSD and metadata caches could stay warm. Output paths and SHA-256 hashes were checked outside the timer. Hardware, memory counters and command lines are recorded per report. These are historical measurements on the specified inputs. On a 2 GiB folder, for example, Zyl took 9.937 s to create a 7z archive and 7-Zip took 9.588 s in a separate series with the OS cache retained.

[Benchmarks](bench/README.md#english) · [RAR](bench/rar-extract-memory.md) · [7z](bench/lzma2-report.md) · [DMG](bench/disk_image/macos-dmg.md)

### ZIP · Windows

Earlier Windows benchmark, Zyl 1.0.3, one folder with 2,270 files (333.44 MiB). The same ZIP was used for extraction. These timings come from a different series than the eight-run comparisons above.

| ZIP | Create (s) | Extract (s) | Archive (MiB) |
|---|---:|---:|---:|
| Zyl 1.0.3 | 2.06 | 3.73 | 116.49 |
| 7-Zip 26.06 | 4.27 | 5.80 | 117.04 |
| Windows File Explorer | 7.31 | 14.65 | 120.56 |

[ZIP measurements](bench/zip-windows-103.json)

On Windows, Zyl creates self-extracting EXE archives that open without Zyl installed. Convert an existing ZIP from its context menu or create an SFX with a password and a choice of extraction folder.

### Download

| System | Package |
|---|---|
| Windows | <a href="https://apps.microsoft.com/detail/9N7LX0B2LGSR"><img src="https://get.microsoft.com/images/en-us%20dark.svg" height="44" alt="Get Zyl from Microsoft Store"></a> |
| Windows x64 | [Installer EXE](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-Windows-Setup-x64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-Windows-Portable-x64.zip) |
| Windows ARM64 | [Installer EXE](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-Windows-Setup-arm64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-Windows-Portable-arm64.zip) |
| macOS, DMG | [Apple Silicon](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-macOS-arm64.dmg) · [Intel](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-macOS-amd64.dmg) |
| Linux, Ubuntu 24.04 | [x86-64](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-linux-amd64.deb) · [ARM64](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-linux-arm64.deb) |

| Windows | macOS | Linux |
|---|---|---|
| ![Windows](docs/archive.png) | ![macOS](docs/macos-archive.png) | ![Linux](docs/linux-archive.png) |

[User guide](https://andqaz.github.io/Zyl/help/en.html) · [Installation and command-line reference](readme.txt) · [Release notes](https://github.com/andqaz/Zyl/releases)

## Русский

Zyl — бесплатный архиватор с открытым исходным кодом для Windows, macOS и Linux. Он создаёт и распаковывает архивы, сжимает отдельные файлы и позволяет извлекать выбранные файлы из образов дисков. Графическое приложение и консольная утилита используют общее ядро на Go. Исходный код распространяется по лицензии MIT.

Скриншоты Windows на английском: [Главное окно](docs/screenshots/en/01-welcome.png) · [Содержимое архива](docs/screenshots/en/02-project-archive.png) · [Создание архива](docs/screenshots/en/03-creating-archive.png)

### Как устроен архиватор

- **ZIP и 7z.** Для ZIP используется Deflate, для 7z — LZMA2. При упаковке в ZIP ядро может сжимать несколько файлов параллельно. Крупный файл оно обрабатывает по блокам, затем записывает их в исходном порядке как одну запись ZIP.
- **Редактирование архивов.** Добавление, переименование и удаление файлов в ZIP и 7z можно объединить в одно сохранение. Для старых ZIP программа определяет кодировку имён и применяет её как при просмотре, так и при распаковке.
- **Интеграция с системой.** Интерфейсы на Win32, AppKit и GTK поддерживают команды Проводника, Finder и Nautilus соответственно. Фоновая проверка обновлений выполняется не чаще раза в 24 часа. Новая версия вступает в работу после завершения текущих операций.

### Поддерживаемые форматы

- Создание и распаковка архивов и образов: ZIP, 7z, TAR, TAR.GZ, TAR.XZ, TAR.ZST, TAR.BZ2, TAR.LZ4, CAB, ISO, DMG.
- Сжатие и распаковка одного файла: GZ, XZ, ZST, BZ2, LZ4.
- Короткие расширения TAR: .tgz, .txz, .tbz и .tbz2.
- RAR можно просматривать и распаковывать. Редактирование содержимого и пакетное сохранение доступны для ZIP и 7z.

### Производительность

На Windows x64 Zyl упаковал 100 000 файлов разного размера и сжимаемости в ZIP за **3,937 с** и распаковал его за **33,991 с**. На том же наборе 7-Zip 26.06 создал ZIP за 4,781 с и распаковал тот же архив за 80,286 с. [Методика, размеры архивов и проверка SHA-256](bench/zip-mixed-131.md).

| Формат | Операция | Zyl | 7-Zip 26.06 | Проводник Windows | Набор |
| --- | --- | ---: | ---: | ---: | --- |
| [TAR.BZ2](bench/tar-bz2-block-order.md) | Создание | 3,449 с | 4,871 с | — | 2 000 файлов |
| [TAR.BZ2](bench/tar-bz2-block-order.md) | Распаковка | 2,101 с | 2,603 с | — | 2 000 файлов |
| [TAR.ZST](bench/tar-zst-extract-7zip-explorer.md) | Распаковка | 0,491 с | 0,923 с | 0,800 с | 2 000 файлов |
| [TAR.GZ](bench/tar-gz-mixed.md) | Распаковка | 0,587 с | 0,943 с | 0,867 с | 2 000 файлов |
| [ISO (смешанные файлы)](bench/disk_image/results.md) | Распаковка | 1,789 с | 3,331 с | 6,257 с | 2 000 файлов |
| [ISO / UDF](bench/disk_image/windows10-udf.md) | Распаковка | 24,623 с | 35,874 с | — | 908 файлов |

В таблице приведены медианы восьми запусков каждой программы. Прочерк означает, что в этой серии время Проводника не измеряли. Для TAR отсчёт начинался после подтверждения в мастере «Извлечь всё». Для ISO со смешанными файлами измеряли копирование с подключённого образа, без времени на подключение.

![Медианное время создания и распаковки TAR.BZ2](bench/tar-bz2-time-ru.png)

При создании TAR.BZ2 обе программы использовали один кодек BZip2 с одинаковыми настройками. Zyl просматривает до 64 заголовков файлов в каталоге и подбирает следующий файл под остаток места в блоке сжатия. До четырёх потоков заранее читают мелкие файлы, крупные передаются потоком. На смешанном наборе получилось 91 873 253 байта против 96 573 481 у 7-Zip. Пиковый расход памяти при создании был выше — 61,49 против 55,07 МиБ. При распаковке этого формата запись ведут два потока. В отдельном тесте solid RAR Zyl тоже закончил раньше (0,907 против 1,153 с), но потребовал больше памяти.

![Пиковый рабочий набор при распаковке RAR](bench/rar-memory-ru.png)

В таблице приведены медианы восьми замеров на программу в Windows x64 в ходе разработки. Для каждого запуска готовили отдельную копию входа без буферизации. Кэши метаданных и SSD могли оставаться прогретыми. Пути и SHA-256 сверяли вне таймера. В отчётах указаны оборудование, счётчики памяти и команды. Результат зависит от данных: например, в отдельной серии без очистки кэша ОС создание 7z из папки объёмом 2 ГиБ заняло 9,937 с у Zyl и 9,588 с у 7-Zip.

[Все замеры](bench/README.md#русский) · [RAR](bench/rar-extract-memory.md) · [7z](bench/lzma2-report.md) · [DMG](bench/disk_image/macos-dmg.md)

### ZIP · Windows

Более ранний тест Zyl 1.0.3 в Windows на папке из 2 270 файлов (333,44 МиБ). Все программы распаковывали один и тот же ZIP. Это отдельная серия замеров.

| ZIP | Создание (с) | Распаковка (с) | Архив (МиБ) |
|---|---:|---:|---:|
| Zyl 1.0.3 | 2,06 | 3,73 | 116,49 |
| 7-Zip 26.06 | 4,27 | 5,80 | 117,04 |
| Проводник Windows | 7,31 | 14,65 | 120,56 |

[Замеры ZIP](bench/zip-windows-103.json)

В Windows можно создать самораспаковывающийся EXE с паролем и выбором папки. Готовый ZIP преобразуется в SFX из контекстного меню. Для распаковки устанавливать Zyl не требуется.

### Скачать

| Система | Пакет |
|---|---|
| Windows | <a href="https://apps.microsoft.com/detail/9N7LX0B2LGSR"><img src="https://get.microsoft.com/images/ru%20dark.svg" height="44" alt="Скачать Zyl из Microsoft Store"></a> |
| Windows x64 | [Установщик EXE](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-Windows-Setup-x64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-Windows-Portable-x64.zip) |
| Windows ARM64 | [Установщик EXE](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-Windows-Setup-arm64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-Windows-Portable-arm64.zip) |
| macOS, DMG | [Apple Silicon](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-macOS-arm64.dmg) · [Intel](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-macOS-amd64.dmg) |
| Linux, Ubuntu 24.04 | [x86-64](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-linux-amd64.deb) · [ARM64](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-linux-arm64.deb) |

| Windows | macOS | Linux |
|---|---|---|
| ![Windows](docs/archive.png) | ![macOS](docs/macos-archive.png) | ![Linux](docs/linux-archive.png) |

[Справка](https://andqaz.github.io/Zyl/help/ru.html) · [Установка и консольные команды](readme.txt) · [История выпусков](https://github.com/andqaz/Zyl/releases)

## Қазақша

Zyl — Windows, macOS және Linux жүйелеріне арналған тегін, бастапқы коды ашық архиватор. Ол архивтерді жасайды және ашады, жеке файлдарды сығады, диск кескінінен таңдалған файлдарды шығарады. Графикалық қолданба мен командалық жол құралы Go тілінде жазылған ортақ архивтеу ядросын пайдаланады. Бастапқы код MIT лицензиясы бойынша таратылады.

Windows интерфейсі ағылшын тілінде: [Басты терезе](docs/screenshots/en/01-welcome.png) · [Архив мазмұны](docs/screenshots/en/02-project-archive.png) · [Архив жасау](docs/screenshots/en/03-creating-archive.png)

### Архивтеу ядросы

- **ZIP және 7z.** Zyl ZIP үшін Deflate, ал 7z үшін LZMA2 алгоритмін қолданады. ZIP жасағанда бірнеше файлды қатар сыға алады. Үлкен файлды блоктарға бөліп сығады да, оларды бастапқы ретімен бір ZIP жазбасына біріктіреді.
- **Архивті өңдеу.** ZIP және 7z архивтеріне файл қосу, атауын өзгерту және жою нәтижелерін бір рет сақтауға болады. Ескі ZIP архивтеріндегі файл атауларының кодталуын Zyl өзі анықтайды. Сол кодтау архивті қарағанда да, файлдарды шығарғанда да қолданылады.
- **Жүйемен біріктіру.** Win32, AppKit және GTK негізіндегі интерфейстер Windows файл жетектеушісімен, Finder және Nautilus бағдарламаларымен жұмыс істейді. Zyl жаңартуларды фондық режимде 24 сағатта бір реттен жиі тексермейді. Жаңа нұсқа ағымдағы жұмыс аяқталғаннан кейін іске қосылады.

### Қолдау көрсетілетін пішімдер

- Архивтер мен диск бейнелерін жасау және ашып шығару: ZIP, 7z, TAR, TAR.GZ, TAR.XZ, TAR.ZST, TAR.BZ2, TAR.LZ4, CAB, ISO, DMG.
- Бір файлды сығу және ашып шығару: GZ, XZ, ZST, BZ2, LZ4.
- TAR пішімінің қысқа кеңейтімдері: .tgz, .txz, .tbz және .tbz2.
- RAR архивінің мазмұнын қарауға және файлдарын шығарып алуға болады. ZIP және 7z архивтерін өңдеп, бірнеше өзгерісті бір рет сақтауға болады.

### Өнімділік

Windows x64 жүйесінде Zyl көлемі мен сығылу дәрежесі әртүрлі 100 000 файлды **3,937 секундта** ZIP мұрағатына жинап, оны **33,991 секундта** ашты. Сол файлдардан 7-Zip 26.06 мұрағатты 4,781 секундта жасады, ал бірдей ZIP файлын 80,286 секундта ашты. [Сынақ әдісі, мұрағат көлемі және SHA-256 тексерісі](bench/zip-mixed-131.md).

| Пішім | Әрекет | Zyl | 7-Zip 26.06 | Windows файл жетектеушісі | Деректер |
| --- | --- | ---: | ---: | ---: | --- |
| [TAR.BZ2](bench/tar-bz2-block-order.md) | Жасау | 3,449 с | 4,871 с | — | 2 000 файл |
| [TAR.BZ2](bench/tar-bz2-block-order.md) | Шығару | 2,101 с | 2,603 с | — | 2 000 файл |
| [TAR.ZST](bench/tar-zst-extract-7zip-explorer.md) | Шығару | 0,491 с | 0,923 с | 0,800 с | 2 000 файл |
| [TAR.GZ](bench/tar-gz-mixed.md) | Шығару | 0,587 с | 0,943 с | 0,867 с | 2 000 файл |
| [ISO (аралас файлдар)](bench/disk_image/results.md) | Шығару | 1,789 с | 3,331 с | 6,257 с | 2 000 файл |
| [ISO / UDF](bench/disk_image/windows10-udf.md) | Шығару | 24,623 с | 35,874 с | — | 908 файл |

Кестеде әр бағдарлама үшін сегіз іске қосудың медианасы берілген. Сызықша сол сынақта Windows файл жетектеушісінің уақыты өлшенбегенін білдіреді. TAR архивтерінде уақыт «Барлығын шығару» терезесіндегі растаудан бастап өлшенді. Аралас файлдары бар ISO үшін жалғанған кескіннен көшіру уақыты ғана есептелді.

![TAR.BZ2 жасау және шығару уақытының медианасы](bench/tar-bz2-time-kk.png)

TAR.BZ2 архивін жасағанда екі бағдарлама да бірдей бапталған BZip2 кодегін қолданды. Zyl әр қалтада 64 файлға дейінгі тақырыптарды қарап, сығу блогында қалған орынға сыятын келесі файлды таңдайды. Төртке дейінгі ағын шағын файлдарды алдын ала оқиды, ал ірі файлдар бөліктермен беріледі. Аралас деректерден Zyl 91 873 253 байт, 7-Zip 96 573 481 байт архив жасады. Сығу кезінде Zyl көбірек жад жұмсады (61,49 және 55,07 МиБ). Осы пішімді ашқанда екі ағын файлдарды дискіге жазады. Solid RAR сынағында да Zyl жұмысты ертерек аяқтады (0,907 және 1,153 с), бірақ көбірек жад пайдаланды.

![RAR ашу кезіндегі жадтың ең жоғары жұмыс жиыны](bench/rar-memory-kk.png)

Кестеде әзірлеу кезінде Windows x64 жүйесінде әр бағдарлама үшін жүргізілген сегіз өлшемнің медианасы берілген. Әр сынаққа кіріс деректерінің жеке көшірмесі буферлеусіз дайындалды. Метадеректер мен SSD кэші сақталуы мүмкін. Файл жолдары мен SHA-256 мәндері уақыт өлшеу аяқталған соң тексерілді. Әр есепте жабдық, жад көрсеткіштері және пәрмендер берілген. Нәтиже деректерге тәуелді: мысалы, жүйе кэші тазартылмаған бөлек сынақта 2 ГиБ қалтадан 7z жасауға Zyl 9,937 с, ал 7-Zip 9,588 с жұмсады.

[Барлық өлшемдер](bench/README.md#қазақша) · [RAR](bench/rar-extract-memory.md) · [7z](bench/lzma2-report.md) · [DMG](bench/disk_image/macos-dmg.md)

### ZIP · Windows

Windows жүйесіндегі бұрынғы сынақта Zyl 1.0.3 нұсқасы мен 2 270 файлы бар қалта (333,44 МиБ) қолданылды. Үш бағдарлама да бір ZIP архивін ашты. Бұл өлшемдер бөлек жүргізілді.

| ZIP | Жасау (с) | Шығару (с) | Архив (МиБ) |
|---|---:|---:|---:|
| Zyl 1.0.3 | 2,06 | 3,73 | 116,49 |
| 7-Zip 26.06 | 4,27 | 5,80 | 117,04 |
| Windows Жетектеушісі | 7,31 | 14,65 | 120,56 |

[ZIP өлшемдері](bench/zip-windows-103.json)

Windows жүйесінде Zyl құпиясөзбен қорғалған, өздігінен ашылатын EXE архивтерін жасайды. ZIP файлын контекстік мәзірден SFX пішіміне түрлендіруге болады. Файлдарды шығару үшін Zyl орнату қажет емес.

### Жүктеп алу

| Жүйе | Пакет |
|---|---|
| Windows | <a href="https://apps.microsoft.com/detail/9N7LX0B2LGSR"><img src="https://get.microsoft.com/images/kk%20dark.svg" height="44" alt="Zyl қолданбасын Microsoft Store дүкенінен жүктеу"></a> |
| Windows x64 | [EXE орнатқышы](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-Windows-Setup-x64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-Windows-Portable-x64.zip) |
| Windows ARM64 | [EXE орнатқышы](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-Windows-Setup-arm64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-Windows-Portable-arm64.zip) |
| macOS, DMG | [Apple Silicon](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-macOS-arm64.dmg) · [Intel](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-macOS-amd64.dmg) |
| Linux, Ubuntu 24.04 | [x86-64](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-linux-amd64.deb) · [ARM64](https://github.com/andqaz/Zyl/releases/download/v1.3.1/Zyl-1.3.1-linux-arm64.deb) |

| Windows | macOS | Linux |
|---|---|---|
| ![Windows](docs/archive.png) | ![macOS](docs/macos-archive.png) | ![Linux](docs/linux-archive.png) |

[Анықтама](https://andqaz.github.io/Zyl/help/kk.html) · [Орнату және командалық жол](readme.txt) · [Шығарылымдар тарихы](https://github.com/andqaz/Zyl/releases)
