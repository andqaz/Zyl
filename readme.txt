Zyl 2.0.5 — Руководство пользователя
Архиватор для Windows, macOS и Linux.

Как сравнить архив с папкой
Windows: Выделите архив или откройте его. В меню «…» нажмите «Сравнить архив с папкой…» и выберите папку, соответствующую корню архива. Zyl сверит содержимое файлов по SHA-256 без распаковки на диск.
В число совпадений входят файлы и папки. У изменённых файлов отличается содержимое. Отсутствующие объекты есть только в архиве, лишние — только в папке. Регистр имён важен. Полный отчёт можно сохранить в JSON.
zyl compare -- Documents.zip Documents

Поддерживаемые форматы
Создание и распаковка архивов и образов: ZIP, 7z, TAR, TAR.GZ, TAR.XZ,
TAR.ZST, TAR.BZ2, TAR.LZ4, CAB, ISO, DMG.
Сжатие и распаковка одного файла: GZ, XZ, ZST, BZ2, LZ4.
Короткие расширения TAR: .tgz, .txz, .tbz и .tbz2.
RAR можно просматривать и распаковывать. Редактирование содержимого и
пакетное сохранение доступны для ZIP и 7z.

Что изменилось в Zyl 1.1.0
В Windows запустите установщик EXE. На Mac перетащите Zyl из DMG в
«Программы». В Ubuntu установите DEB для своей архитектуры. Для просмотра
содержимого выберите «Открыть архив». Чтобы извлечь часть архива, выделите
нужные элементы и выберите «Извлечь выбранное».

https://andqaz.github.io/Zyl/#release-110

Установка и первый запуск Zyl в macOS 27
1. Скачайте DMG из официального выпуска Zyl. Для Mac с чипом Apple серии M
   выберите arm64, для Mac с процессором Intel — amd64. Тип процессора указан
   в меню  → «Об этом Mac».
2. Откройте DMG в Finder и перетащите Zyl в папку «Программы». Когда
   копирование закончится, извлеките образ и дважды нажмите Zyl в папке
   «Программы».
3. Если macOS сообщает, что Apple не удалось проверить Zyl, закройте
   предупреждение кнопкой «Готово». Откройте  → «Системные настройки» →
   «Конфиденциальность и безопасность». В разделе безопасности найдите
   сообщение именно о Zyl и нажмите «Всё равно открыть» (Open Anyway).
4. Подтвердите действие паролем или Touch ID, если потребуется, и нажмите
   «Открыть». В дальнейшем запускайте Zyl обычным способом. Разрешение
   действует только для Zyl, защита Gatekeeper остаётся включённой.

Выпуск Zyl на GitHub
https://github.com/andqaz/Zyl/releases/latest
Инструкция Apple
https://support.apple.com/ru-ru/102445

Работа с архивами
Откройте Zyl из меню «Пуск». Перетащите файлы в область создания архива или
выберите «Открыть архив» для просмотра. При перетаскивании архивов слева
появляется область распаковки. В окне просмотра доступны добавление, удаление
и проверка архива. Для выборочной распаковки выделите элементы с Ctrl или
Shift и выберите «Извлечь выбранное…» в контекстном меню.
Включите «Пакетный режим», чтобы добавить, заменить и удалить несколько
элементов за одно сохранение. Число на кнопке «Сохранить» показывает
количество действий в очереди. При закрытии окна можно сохранить изменения,
отказаться от них или вернуться к работе.

Проводник и настройки
Установка в Windows не требует прав администратора. В параметрах выберите
язык, типы файлов и ярлык на рабочем столе. Ярлык в «Пуск» создаётся всегда.
Для тихой установки используйте /quiet, для показа прогресса — /passive. Чтобы
распаковывать архивы двойным щелчком, назначьте Zyl приложением по умолчанию в
параметрах Windows. Основное меню Windows 11 требует режима разработчика. В
остальных случаях используйте расширенное меню. В настройках Zyl можно
изменить язык, тему и действие при совпадении имён файлов. Справка открывается
клавишей F1 в главном окне. Удаление доступно через список установленных
приложений Windows.

На вкладке «Обновления» в настройках можно отключить фоновую проверку и посмотреть её статус. Zyl проверяет выпуски не чаще раза в 24 часа, загружает новую версию и переключается на неё после завершения работы.

Для старых ZIP режим «Авто» определяет кодировку по именам файлов.
В окне ZIP выберите «Кодировка», если старые имена отображаются неверно. Выбор
действует для этого окна при просмотре и распаковке. Чтобы переименовать файл
или папку, выделите один элемент и нажмите F2. В пакетном режиме подтвердите
изменения кнопкой «Сохранить».

Командная строка
Примеры для cmd.exe. Задайте путь к программе первой командой, затем выберите
нужный пример. Исходная папка должна существовать. Для результата укажите
новое имя вне неё. pack создаёт архив, extract распаковывает, list выводит
список, read пишет байты элемента в stdout, add добавляет каталог в новую
копию архива, replace заменяет элемент в новой копии ZIP. Уровни сжатия — 1, 5
и 9. Для ZIP параметр -j задаёт число работников (0 автоматически, до 8).
-password запрашивает пароль, -native выбирает внешний декодер, -cp задаёт
кодовую страницу имён старого ZIP.

ISO и DMG можно создать из файла или папки, открыть для просмотра
и извлечь целиком либо частично. Zyl создаёт образы данных ISO/Joliet
и несжатые DMG с той же файловой системой. Примеры команд:
  zyl pack Projects projects.iso
  zyl list projects.iso
  zyl extract projects.iso Projects-copy
Для создания DMG укажите имя projects.dmg. В Linux нужен bsdtar.

CAB можно создать, просмотреть и распаковать. Запись поддерживает один
том до 2 ГиБ. Пароли и пустые каталоги в CAB не сохраняются.
RAR открывается для просмотра и распаковки. В консоли используйте list,
catalog, read и extract. Для solid-RAR используется комплектный 7-Zip.

В локальной CLI-сборке pack, extract, list и read также поддерживают
.tar.gz (.tgz), .tar.xz (.txz), .tar.lz4 и .tar.bz2 (.tbz, .tbz2).

Один файл можно сжать в .gz, .xz, .zst, .bz2 или .lz4. Для decompress
укажите новое имя результата. Составное расширение .tar.gz выбирает TAR.

set "ZYL=%LOCALAPPDATA%\Programs\Zyl\zyl.exe"
"%ZYL%" --version
"%ZYL%" compress server.log server.log.gz
"%ZYL%" decompress server.log.gz restored.log
"%ZYL%" pack "C:\Data\Photos" "C:\Data\photos.cab"
"%ZYL%" pack -level 1 "C:\Data\Photos" "C:\Data\photos.tar.xz"
"%ZYL%" pack -level 1 "C:\Data\Photos" "C:\Data\photos.tar.lz4"
"%ZYL%" pack -level 1 "C:\Data\Photos" "C:\Data\photos.tar.bz2"
"%ZYL%" pack -level 1 "C:\Data\Photos" "C:\Data\photos.tar.gz"
"%ZYL%" pack -level 5 -j 8 "C:\Data\Photos" "C:\Data\photos.zip"
"%ZYL%" pack -level 5 -password "C:\Data\Photos" "C:\Data\private.7z"
"%ZYL%" pack -solid "C:\Data\Photos" "C:\Data\photos-solid.7z"
"%ZYL%" extract -j 4 "C:\Data\photos.zip" "C:\Data\Restored"
"%ZYL%" extract -native "C:\Data\private.7z" "C:\Data\PrivateRestored"
"%ZYL%" list "C:\Data\photos.zip"
"%ZYL%" list -cp 866 "C:\Data\legacy.zip"
"%ZYL%" read "C:\Data\photos.zip" "photo.jpg" > "C:\Data\copy.jpg"
"%ZYL%" add "C:\Data\photos.zip" "C:\Data\More" "C:\Data\updated.zip"
"%ZYL%" replace "C:\Data\photos.zip" "photo.jpg" "C:\Data\new.jpg" ^
  "C:\Data\edited.zip"

------------------------------

Zyl 2.0.5 — Пайдаланушы нұсқаулығы
Windows, macOS және Linux жүйелеріне арналған архиватор.

Архивті қалтамен салыстыру
Windows: Архивті белгілеңіз немесе ашыңыз. «…» мәзірінен «Архивті қалтамен салыстыру…» пәрменін таңдап, архивтің түбіріне сәйкес қалтаны көрсетіңіз. Zyl файлдарды дискіге шығармай, мазмұнын SHA-256 арқылы салыстырады.
Сәйкестіктер санына файлдар мен қалталар кіреді. Өзгерген файлдардың мазмұны бөлек. Жетіспейтін нысандар тек архивте, артық нысандар тек қалтада бар. Атауларда бас және кіші әріптер ажыратылады. Толық есепті JSON пішімінде сақтауға болады.
zyl compare -- Documents.zip Documents

Қолдау көрсетілетін пішімдер
Архивтер мен диск бейнелерін жасау және ашып шығару: ZIP, 7z, TAR, TAR.GZ,
TAR.XZ, TAR.ZST, TAR.BZ2, TAR.LZ4, CAB, ISO, DMG.
Бір файлды сығу және ашып шығару: GZ, XZ, ZST, BZ2, LZ4.
TAR пішімінің қысқа кеңейтімдері: .tgz, .txz, .tbz және .tbz2.
RAR архивінің мазмұнын қарауға және файлдарын шығарып алуға болады. ZIP және
7z архивтерін өңдеп, бірнеше өзгерісті бір рет сақтауға болады.

Zyl 1.1.0 нұсқасындағы өзгерістер
Windows жүйесінде EXE орнатқышын іске қосыңыз. Mac жүйесінде Zyl қолданбасын
DMG ішінен Applications қалтасына сүйреп апарыңыз. Ubuntu жүйесінде
процессорыңызға сәйкес DEB пакетін орнатыңыз. Архивті қарап шығу үшін оны
Zyl ішінде ашыңыз. Файлдардың бір бөлігін ғана шығару үшін қажетті
элементтерді белгілеп, таңдалғандарын шығару пәрменін таңдаңыз.

https://andqaz.github.io/Zyl/kk.html#release-110

macOS 27 жүйесіне Zyl орнату және алғаш рет ашу
1. DMG файлын Zyl жобасының GitHub-тағы ресми шығарылымынан жүктеңіз. Apple M
   сериялы чипі бар Mac үшін arm64, Intel процессоры бар Mac үшін amd64
   нұсқасын таңдаңыз. Чип түрін  → About This Mac мәзірінен көре аласыз.
2. Finder ішінде DMG файлын ашып, Zyl қолданбасын Applications қалтасына
   сүйреп апарыңыз. Көшіру аяқталғанда диск бейнесін шығарып, Applications
   қалтасындағы Zyl белгішесін екі рет басыңыз.
3. Егер macOS жүйесі Apple компаниясы Zyl қолданбасын тексере алмағанын
   хабарласа, Done түймесімен ескертуді жабыңыз.  → System Settings → Privacy
   & Security бөліміне өтіңіз. Қауіпсіздік бөліміндегі Zyl туралы хабардың
   жанынан Open Anyway түймесін басыңыз.
4. Сұралса, құпиясөз немесе Touch ID арқылы растаңыз да, Open түймесін
   басыңыз. Келесі жолы Zyl қолданбасын әдеттегідей аша аласыз. Рұқсат тек Zyl
   үшін беріледі, Gatekeeper қорғанысы қосулы қалады.

GitHub-тағы Zyl шығарылымы
https://github.com/andqaz/Zyl/releases/latest
Apple нұсқаулығы
https://support.apple.com/en-us/102445

Архивпен жұмыс
Zyl қолданбасын «Бастау» мәзірінен іске қосыңыз. Архив жасау үшін файлдарды
жасау аймағына сүйреңіз. Архивті қарау үшін ашу пәрменін таңдаңыз. Архивтерді
сүйрегенде сол жақта оларды шығару аймағы пайда болады. Қарау терезесінде файл
қосуға, элементтерді жоюға және архивтің тұтастығын тексеруге болады. Қажетті
элементтерді Ctrl немесе Shift арқылы белгілеп, контекстік мәзірден
таңдалғандарын шығару пәрменін таңдаңыз.
Бір рет сақтап, бірнеше элементті қосу, ауыстыру және жою үшін «Топтық режим»
тармағын қосыңыз. «Сақтау» түймесіндегі сан кезектегі әрекеттер санын
көрсетеді. Терезені жапқанда өзгерістерді сақтауға, олардан бас тартуға немесе
жұмысқа оралуға болады.

Жетектеуші және баптаулар
Орнату параметрлерінен тілді, файл түрлерін және жұмыс үстеліндегі таңбашаны
таңдаңыз. «Бастау» мәзірінде таңбаша әрқашан жасалады. Үнсіз орнату үшін
/quiet, ал орындалу барысын көрсету үшін /passive параметрін пайдаланыңыз.
Екі рет шертіп шығару үшін Windows параметрлерінде Zyl қолданбасын әдепкі
бағдарлама ретінде белгілеңіз. Windows 11 негізгі мәзірі үшін әзірлеуші режимі
қажет. Басқа жағдайда кеңейтілген мәзірді пайдаланыңыз. Zyl баптауларында
тілді, тақырыпты және аттас файлдарды өңдеу тәртібін өзгертуге болады. Негізгі
терезеде F1 пернесі анықтаманы ашады. Бағдарламаны Windows жүйесіндегі
орнатылған қолданбалар тізімінен жоюға болады.

Баптаулардағы «Жаңартулар» қойындысында автоматты тексеруді қосуға немесе өшіруге және оның күйін көруге болады. Zyl жаңа нұсқаны 24 сағатта бір реттен жиі тексермейді. Жүктелген нұсқа жұмысты аяқтағаннан кейін іске қосылады.

Ескі ZIP архивтерінде «Авто» режимі кодтауды файл атаулары бойынша анықтайды.
ZIP терезесінде ескі атаулар қате көрінсе, «Кодтау» мәзірін ашыңыз. Таңдау осы
терезеде архивті қарауға және шығаруға қолданылады. Файлдың немесе қалтаның
атауын өзгерту үшін оны таңдап, F2 пернесін басыңыз. Топтық режимде «Сақтау»
түймесін басыңыз.

Пәрмен жолы
Мысалдар cmd.exe үшін берілген. Алдымен бағдарлама жолын орнатыңыз, содан
кейін қажетті пәрменді таңдаңыз. Кіріс бумасы бар болуы керек. Нәтижеге сол
бумадан тыс жаңа атау беріңіз. pack архив жасайды, extract шығарады, list
тізімді көрсетеді, read файл байттарын stdout ағынына жазады, add буманы
архивтің жаңа көшірмесіне қосады, replace жаңа ZIP көшірмесіндегі файлды
ауыстырады. Сығу деңгейлері — 1, 5 және 9. ZIP үшін -j ағындар санын береді (0
автоматты, ең көбі 8). -password құпиясөзді сұратады, -native сыртқы декодерді
қолданады, -cp ескі ZIP атауларының кодтық бетін таңдайды.

ISO және DMG дискілік бейнесін файлдан немесе бумадан жасауға,
мазмұнын қарауға, бәрін немесе таңдалған файлдарды шығаруға болады.
Zyl ISO/Joliet бейнесін және осы файлдық жүйесі бар сығылмаған DMG
жасайды. Linux жүйесінде бейне жасау үшін bsdtar қажет.
  zyl pack Projects projects.dmg
  zyl list projects.dmg
  zyl extract projects.dmg Projects-copy

CAB архивін жасауға, қарауға және ашуға болады. Бір томның шегі —
2 ГиБ. CAB құпиясөздер мен бос бумаларды сақтамайды.
RAR архивтерін қарап шығуға және ашуға болады. Консоль пәрмендері —
list, catalog, read және extract. Solid RAR үшін 7-Zip қолданылады.

Жергілікті CLI жинағында pack, extract, list және read пәрмендері
.tar.gz (.tgz), .tar.xz (.txz), .tar.lz4 және .tar.bz2 (.tbz, .tbz2)
пішімдерін де қолдайды.

Бір файлды .gz, .xz, .zst, .bz2 немесе .lz4 пішіміне сығуға болады.
Бұрыннан бар файл сақталады. decompress үшін жаңа файл атауын көрсетіңіз.

set "ZYL=%LOCALAPPDATA%\Programs\Zyl\zyl.exe"
"%ZYL%" --version
"%ZYL%" compress server.log server.log.gz
"%ZYL%" decompress server.log.gz restored.log
"%ZYL%" pack "C:\Data\Photos" "C:\Data\photos.cab"
"%ZYL%" pack -level 1 "C:\Data\Photos" "C:\Data\photos.tar.xz"
"%ZYL%" pack -level 1 "C:\Data\Photos" "C:\Data\photos.tar.lz4"
"%ZYL%" pack -level 1 "C:\Data\Photos" "C:\Data\photos.tar.bz2"
"%ZYL%" pack -level 1 "C:\Data\Photos" "C:\Data\photos.tar.gz"
"%ZYL%" pack -level 5 -j 8 "C:\Data\Photos" "C:\Data\photos.zip"
"%ZYL%" pack -level 5 -password "C:\Data\Photos" "C:\Data\private.7z"
"%ZYL%" pack -solid "C:\Data\Photos" "C:\Data\photos-solid.7z"
"%ZYL%" extract -j 4 "C:\Data\photos.zip" "C:\Data\Restored"
"%ZYL%" extract -native "C:\Data\private.7z" "C:\Data\PrivateRestored"
"%ZYL%" list "C:\Data\photos.zip"
"%ZYL%" list -cp 866 "C:\Data\legacy.zip"
"%ZYL%" read "C:\Data\photos.zip" "photo.jpg" > "C:\Data\copy.jpg"
"%ZYL%" add "C:\Data\photos.zip" "C:\Data\More" "C:\Data\updated.zip"
"%ZYL%" replace "C:\Data\photos.zip" "photo.jpg" "C:\Data\new.jpg" ^
  "C:\Data\edited.zip"

------------------------------

Zyl 2.0.5 — User guide
An archiver for Windows, macOS and Linux.

Compare an archive with a folder
Windows: Select the archive or open it, then choose … → Compare archive with folder… and select the folder that corresponds to the archive root. Zyl compares file contents using SHA-256 without extracting them to disk.
The report counts matching files and folders. Changed files have different contents. Missing items exist only in the archive. Extra items exist only in the folder. Names are case-sensitive. Save the full report as JSON.
zyl compare -- Documents.zip Documents

Supported formats
Create and extract archives and disk images: ZIP, 7z, TAR, TAR.GZ, TAR.XZ,
TAR.ZST, TAR.BZ2, TAR.LZ4, CAB, ISO, DMG.
Compress and decompress a single file: GZ, XZ, ZST, BZ2, LZ4.
Short TAR extensions: .tgz, .txz, .tbz and .tbz2.
Browse and extract RAR archives. ZIP and 7z also support editing entries and
saving several changes at once.

What changed in Zyl 1.1.0
On Windows, run the EXE installer. On Mac, drag Zyl from the DMG into
Applications. On Ubuntu, install the DEB for your architecture. Choose Open
archive to browse its contents. To extract just part of the archive, select
the items and choose Extract selected.

https://andqaz.github.io/Zyl/en.html#release-110

Install and open Zyl for the first time on macOS 27
1. Download the DMG from the official Zyl release. Choose arm64 for an Apple
   M-series chip or amd64 for an Intel processor. To check your Mac, open the
   Apple menu  and choose About This Mac.
2. Open the DMG in Finder and drag Zyl into Applications. Once copying
   finishes, eject the disk image and double-click Zyl in Applications.
3. If macOS says Apple could not verify Zyl, dismiss the alert with Done. Open
   Apple menu  → System Settings → Privacy & Security. In the Security
   section, find the message naming Zyl and click Open Anyway.
4. Confirm with your password or Touch ID if prompted, then click Open. You
   can now launch Zyl normally. This exception applies only to Zyl. Gatekeeper
   stays enabled.

Zyl release on GitHub
https://github.com/andqaz/Zyl/releases/latest
Apple’s guide
https://support.apple.com/en-us/102445

Working with archives
Launch Zyl from Start. Drop files onto the creation area to make an archive,
or choose Open archive to browse one. Dragging archives also reveals an
extraction area on the left. Use the toolbar to add files, remove entries or
test integrity. Select entries with Ctrl or Shift and choose Extract selected
from the context menu to extract just those entries.
Turn on Batch mode to add, replace and delete entries in one save. The number
on the Save button shows how many changes are queued. When closing the window,
you can save the archive, discard changes or return to editing.

Explorer and preferences
In Options, choose the language, file types and desktop shortcut. A Start
menu shortcut is always created. Use /quiet for unattended setup or /passive
for progress only. No administrator access is needed. Select Zyl in
Windows Default apps to extract by double-clicking. The Windows 11 primary
menu requires Developer Mode. Otherwise use the extended menu. Change
language, theme and file conflict handling in Zyl settings. Press F1 in the
main window for help. Remove Zyl through Windows Installed apps.

In Settings → Updates you can turn background updates on or off and see the last check’s status. Zyl checks at most once every 24 hours. It downloads the new version and activates it after you finish using Zyl.

For older ZIP archives, Auto detects the encoding from the file names.
In a ZIP window, use Encoding if older names display incorrectly. The
selection applies to browsing and extraction in that window. Select one file
or folder and press F2 to rename it. In batch mode, choose Save to commit the
change.

Command line
These examples use cmd.exe. Set the executable path first, then choose the
command you need. Use an existing input folder and a new output name outside
it. pack creates an archive, extract unpacks it, list shows entries, read
writes file bytes to stdout, add adds a folder to a new archive copy, and
replace replaces an entry in a new ZIP copy. Compression levels are 1, 5 and
9. For ZIP, -j selects the worker count (0 for automatic, up to 8). -password
prompts for a password, -native selects the external decoder, and -cp
specifies the code page for legacy ZIP names.

Create an ISO or DMG from a file or folder, browse its contents, or
extract all or selected files. Zyl writes ISO/Joliet data images and
uncompressed DMGs containing the same filesystem. Image creation on
Linux requires bsdtar.
  zyl pack Projects projects.iso
  zyl list projects.iso
  zyl extract projects.iso Projects-copy
Use projects.dmg as the output name to create a DMG.

CAB supports creation, browsing and extraction. Output is a single
volume under 2 GiB. CAB cannot store passwords or empty directories.
RAR archives support browsing and extraction with list, catalog, read
and extract. Solid RAR archives use the bundled 7-Zip decoder.

The local CLI build supports .tar.gz (.tgz), .tar.xz (.txz), .tar.lz4 and
.tar.bz2 (.tbz, .tbz2) with pack, extract, list and read.

Compress a single file as .gz, .xz, .zst, .bz2 or .lz4. Give decompress
a new output filename. A compound extension such as .tar.gz selects TAR.

set "ZYL=%LOCALAPPDATA%\Programs\Zyl\zyl.exe"
"%ZYL%" --version
"%ZYL%" compress server.log server.log.gz
"%ZYL%" decompress server.log.gz restored.log
"%ZYL%" pack "C:\Data\Photos" "C:\Data\photos.cab"
"%ZYL%" pack -level 1 "C:\Data\Photos" "C:\Data\photos.tar.xz"
"%ZYL%" pack -level 1 "C:\Data\Photos" "C:\Data\photos.tar.lz4"
"%ZYL%" pack -level 1 "C:\Data\Photos" "C:\Data\photos.tar.bz2"
"%ZYL%" pack -level 1 "C:\Data\Photos" "C:\Data\photos.tar.gz"
"%ZYL%" pack -level 5 -j 8 "C:\Data\Photos" "C:\Data\photos.zip"
"%ZYL%" pack -level 5 -password "C:\Data\Photos" "C:\Data\private.7z"
"%ZYL%" pack -solid "C:\Data\Photos" "C:\Data\photos-solid.7z"
"%ZYL%" extract -j 4 "C:\Data\photos.zip" "C:\Data\Restored"
"%ZYL%" extract -native "C:\Data\private.7z" "C:\Data\PrivateRestored"
"%ZYL%" list "C:\Data\photos.zip"
"%ZYL%" list -cp 866 "C:\Data\legacy.zip"
"%ZYL%" read "C:\Data\photos.zip" "photo.jpg" > "C:\Data\copy.jpg"
"%ZYL%" add "C:\Data\photos.zip" "C:\Data\More" "C:\Data\updated.zip"
"%ZYL%" replace "C:\Data\photos.zip" "photo.jpg" "C:\Data\new.jpg" ^
  "C:\Data\edited.zip"

Copyright (C) 2026, Andrey Komarov. Zyl Source Available License 1.0. See LICENSE.txt.
Source and codec patches: https://github.com/andqaz/Zyl
See LICENSE.txt, 7zip-*.txt and libdeflate-COPYING.txt.
