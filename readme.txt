Zyl 1.0.3 — Руководство пользователя
Быстрый архиватор ZIP и 7z для Windows.

Работа с архивами
Откройте Zyl из меню «Пуск». Перетащите файлы в область создания архива или выберите «Открыть архив» для просмотра. При перетаскивании архивов слева появляется область распаковки. В окне просмотра доступны добавление, удаление и проверка архива. Для выборочной распаковки выделите элементы с Ctrl или Shift и выберите «Извлечь выбранное…» в контекстном меню.

Проводник и настройки
При установке отдельно выберите ZIP, 7z и команды меню Проводника. Чтобы распаковывать архивы двойным щелчком, назначьте Zyl приложением по умолчанию в параметрах Windows. Основное меню Windows 11 требует режима разработчика. В остальных случаях используйте расширенное меню. В настройках Zyl можно изменить язык, тему и действие при совпадении имён файлов. Справка открывается клавишей F1 в главном окне. Удаление доступно через список установленных приложений Windows.

Командная строка
Примеры для cmd.exe. Задайте путь к программе первой командой, затем выберите нужный пример. Исходная папка должна существовать. Для результата укажите новое имя вне неё. pack создаёт архив, extract распаковывает, list выводит список, read пишет байты элемента в stdout, add добавляет каталог в новую копию архива, replace заменяет элемент в новой копии ZIP. Уровни сжатия — 1, 5 и 9. Для ZIP параметр -j задаёт число работников (0 автоматически, до 8). -password запрашивает пароль, -native выбирает внешний декодер, -cp задаёт кодовую страницу имён старого ZIP.

set "ZYL=%LOCALAPPDATA%\Programs\Zyl\zyl.exe"
"%ZYL%" --version
"%ZYL%" pack -level 5 -j 8 "C:\Data\Photos" "C:\Data\photos.zip"
"%ZYL%" pack -level 5 -password "C:\Data\Photos" "C:\Data\private.7z"
"%ZYL%" extract -j 4 "C:\Data\photos.zip" "C:\Data\Restored"
"%ZYL%" extract -native "C:\Data\private.7z" "C:\Data\PrivateRestored"
"%ZYL%" list "C:\Data\photos.zip"
"%ZYL%" list -cp 866 "C:\Data\legacy.zip"
"%ZYL%" read "C:\Data\photos.zip" "photo.jpg" > "C:\Data\copy.jpg"
"%ZYL%" add "C:\Data\photos.zip" "C:\Data\More" "C:\Data\updated.zip"
"%ZYL%" replace "C:\Data\photos.zip" "photo.jpg" "C:\Data\new.jpg" "C:\Data\edited.zip"

------------------------------

Zyl 1.0.3 — Пайдаланушы нұсқаулығы
Windows жүйесіне арналған жылдам ZIP және 7z архиваторы.

Архивпен жұмыс
Zyl қолданбасын «Бастау» мәзірінен іске қосыңыз. Архив жасау үшін файлдарды жасау аймағына сүйреңіз. Архивті қарау үшін ашу пәрменін таңдаңыз. Архивтерді сүйрегенде сол жақта оларды шығару аймағы пайда болады. Қарау терезесінде файл қосуға, элементтерді жоюға және архивтің тұтастығын тексеруге болады. Қажетті элементтерді Ctrl немесе Shift арқылы белгілеп, контекстік мәзірден таңдалғандарын шығару пәрменін таңдаңыз.

Жетектеуші және баптаулар
Орнату кезінде ZIP, 7z және Жетектеуші мәзірінің пәрмендерін бөлек таңдаңыз. Екі рет шертіп шығару үшін Windows параметрлерінде Zyl қолданбасын әдепкі бағдарлама ретінде белгілеңіз. Windows 11 негізгі мәзірі үшін әзірлеуші режимі қажет. Басқа жағдайда кеңейтілген мәзірді пайдаланыңыз. Zyl баптауларында тілді, тақырыпты және аттас файлдарды өңдеу тәртібін өзгертуге болады. Негізгі терезеде F1 пернесі анықтаманы ашады. Бағдарламаны Windows жүйесіндегі орнатылған қолданбалар тізімінен жоюға болады.

Пәрмен жолы
Мысалдар cmd.exe үшін берілген. Алдымен бағдарлама жолын орнатыңыз, содан кейін қажетті пәрменді таңдаңыз. Кіріс бумасы бар болуы керек. Нәтижеге сол бумадан тыс жаңа атау беріңіз. pack архив жасайды, extract шығарады, list тізімді көрсетеді, read файл байттарын stdout ағынына жазады, add буманы архивтің жаңа көшірмесіне қосады, replace жаңа ZIP көшірмесіндегі файлды ауыстырады. Сығу деңгейлері — 1, 5 және 9. ZIP үшін -j ағындар санын береді (0 автоматты, ең көбі 8). -password құпиясөзді сұратады, -native сыртқы декодерді қолданады, -cp ескі ZIP атауларының кодтық бетін таңдайды.

set "ZYL=%LOCALAPPDATA%\Programs\Zyl\zyl.exe"
"%ZYL%" --version
"%ZYL%" pack -level 5 -j 8 "C:\Data\Photos" "C:\Data\photos.zip"
"%ZYL%" pack -level 5 -password "C:\Data\Photos" "C:\Data\private.7z"
"%ZYL%" extract -j 4 "C:\Data\photos.zip" "C:\Data\Restored"
"%ZYL%" extract -native "C:\Data\private.7z" "C:\Data\PrivateRestored"
"%ZYL%" list "C:\Data\photos.zip"
"%ZYL%" list -cp 866 "C:\Data\legacy.zip"
"%ZYL%" read "C:\Data\photos.zip" "photo.jpg" > "C:\Data\copy.jpg"
"%ZYL%" add "C:\Data\photos.zip" "C:\Data\More" "C:\Data\updated.zip"
"%ZYL%" replace "C:\Data\photos.zip" "photo.jpg" "C:\Data\new.jpg" "C:\Data\edited.zip"

------------------------------

Zyl 1.0.3 — User guide
Fast ZIP and 7z archiver for Windows.

Working with archives
Launch Zyl from Start. Drop files onto the creation area to make an archive, or choose Open archive to browse one. Dragging archives also reveals an extraction area on the left. Use the toolbar to add files, remove entries or test integrity. Select entries with Ctrl or Shift and choose Extract selected from the context menu to extract just those entries.

Explorer and preferences
Choose ZIP, 7z and Explorer commands separately during setup. Select Zyl in Windows Default apps to extract by double-clicking. The Windows 11 primary menu requires Developer Mode. Otherwise use the extended menu. Change language, theme and file conflict handling in Zyl settings. Press F1 in the main window for help. Remove Zyl through Windows Installed apps.

Command line
These examples use cmd.exe. Set the executable path first, then choose the command you need. Use an existing input folder and a new output name outside it. pack creates an archive, extract unpacks it, list shows entries, read writes file bytes to stdout, add adds a folder to a new archive copy, and replace replaces an entry in a new ZIP copy. Compression levels are 1, 5 and 9. For ZIP, -j selects the worker count (0 for automatic, up to 8). -password prompts for a password, -native selects the external decoder, and -cp specifies the code page for legacy ZIP names.

set "ZYL=%LOCALAPPDATA%\Programs\Zyl\zyl.exe"
"%ZYL%" --version
"%ZYL%" pack -level 5 -j 8 "C:\Data\Photos" "C:\Data\photos.zip"
"%ZYL%" pack -level 5 -password "C:\Data\Photos" "C:\Data\private.7z"
"%ZYL%" extract -j 4 "C:\Data\photos.zip" "C:\Data\Restored"
"%ZYL%" extract -native "C:\Data\private.7z" "C:\Data\PrivateRestored"
"%ZYL%" list "C:\Data\photos.zip"
"%ZYL%" list -cp 866 "C:\Data\legacy.zip"
"%ZYL%" read "C:\Data\photos.zip" "photo.jpg" > "C:\Data\copy.jpg"
"%ZYL%" add "C:\Data\photos.zip" "C:\Data\More" "C:\Data\updated.zip"
"%ZYL%" replace "C:\Data\photos.zip" "photo.jpg" "C:\Data\new.jpg" "C:\Data\edited.zip"

Copyright (C) 2026, Andrey Komarov. MIT.
Source and codec patches: https://github.com/andqaz/Zyl/tree/v1.0.3
See LICENSE.txt, 7zip-*.txt and libdeflate-COPYING.txt.
