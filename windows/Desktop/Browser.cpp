// Навигация по виртуальным папкам архива. Системный ListView запрашивает строки по мере отображения.
#include "ArchiveDrop.h"
#include "MemberPreview.h"
#include "../Progress/Volumes.h"
#include "ArchiveViewTask.h"
#include "UpdateWorkflow.h"
#include "../Updater/UpdateRequest.h"
#include "PendingChanges.h"
#include "ArchiveExport.h"
#include "ArchiveTools.h"
#include "Desktop.h"
#include "../ArchiveSignature.h"
#include "ExtractSelection.h"
#include "WelcomeDrop.h"
#include <deque>
#include "Ids.h"
#include "PopupTheme.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <future>
#include <map>
#include <set>
#include <unordered_set>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <winrt/base.h>
enum class ViewChange { Archive, Folder, Search, Sort };
struct Browser
{
    // Тема, переводы и настройки действий для этого окна.
    Options o;
    UpdateWorkflow updates;
    bool batchMode = false;
    std::vector<PendingChange> pending;
    // Архив, каталог которого сейчас показан в списке.
    Session session;
    unsigned depth = 0;
    std::wstring parentPath;
    bool mismatchedType = false;
    bool readOnlyArchive() const
    {
        const auto ext = session.archive.extension();
        return depth != 0 || mismatchedType || (!session.archive.empty() && _wcsicmp(ext.c_str(), L".zip") && _wcsicmp(ext.c_str(), L".7z"));
    }
    // Отдельная рабочая копия для каждого документа, открытого во внешнем редакторе.
    std::map<std::wstring, Session> edits;
    // entries хранит каталог целиком, visible — строки текущей папки после поиска и сортировки.
    std::vector<Entry> entries, preview;
    ArchiveRows visible;
    ArchiveIndex index;
    // Задача завершается до освобождения записей и индекса.
    std::unique_ptr<ArchiveViewTask> viewTask;
    std::wstring requestedRoot, locate;
    ViewChange requestedChange = ViewChange::Archive;
    // Префикс текущей виртуальной папки в именах записей.
    std::wstring folder;
    // Фактический префикс результатов. Очистка поиска возвращает открытую папку.
    std::wstring viewRoot;
    // Путь для отложенного открытия после создания окна или перетаскивания архива.
    fs::path initial;
    // Тип набора и выбранная половина нужны только между DragEnter и DragLeave/Drop.
    DropZone dropZone = DropZone::Hidden;
    bool dropArchives = false;
    // Следующий архив запускается после завершения предыдущего, включая диалог пароля.
    std::deque<std::wstring> extractQueue;
    // Номер заголовка ListView, задающего порядок строк.
    int sortColumn = 0;
    // Направление текущей сортировки сохраняется при обновлении списка.
    bool descending = false;
    // Состояние задания должно пережить возврат из обработчика команды.
    std::shared_ptr<Operation> change;
    // Результат фоновой операции забирает UI-поток перед обновлением каталога.
    std::future<int> changed;
    // Окно прогресса обслуживает собственную очередь сообщений.
    std::thread progressThread;
    // При сбросе на строку папки файлы добавляются в неё, при сбросе на фон — в текущую папку.
    std::wstring targetFolder;
    // Оболочка может продолжать читать перетаскиваемые данные после возврата DoDragDrop.
    winrt::com_ptr<IDataObjectAsyncCapability> exporting;
    // Пока оболочка читает записи, архив остаётся открытым без совместной записи.
    Handle exportLock;
    // Отложенное закрытие после завершения текущего задания.
    bool closing = false;
    // При закрытии во время уже начатого сохранения отдельно проверяем открытые документы.
    bool reviewAfterSave = false;
    bool closeAfterSave = false;
    bool closeApproved = false;
    // Защита от повторного запуска команды, пока просмотрщик занят.
    bool busy = false;
    bool closePending = false;
};

static void Layout(HWND w)
{
    if (GetPropW(w, L"ZylArchive"))
    {
        LayoutArchive(w);
        return;
    }
    if (GetPropW(w, L"ZylToolOptions"))
        Welcome(w, true, *static_cast<Options *>(GetPropW(w, L"ZylToolOptions")));
}

static Session *SelectedEdit(HWND w, Browser &b)
{
    // Индекс относится к текущему представлению списка. Минус один означает отсутствие подходящей строки.
    int i = ListView_GetNextItem(GetDlgItem(w, ID_LIST), -1, LVNI_SELECTED);
    if (i < 0 || size_t(i) >= b.visible.size() || b.visible[i].folder)
        return nullptr;
    // По имени записи ищем уже открытую рабочую копию.
    auto it = b.edits.find(b.visible[i].name);
    return it == b.edits.end() ? nullptr : &it->second;
}

static void CloseEdits(HWND w, Browser &b, bool notify = true)
{
    for (auto &[key, edit] : b.edits)
    {
        // Путь для текущего действия сохраняется до обновления представления.
        auto path = edit.file;
        Release(edit);
        if (notify && !path.empty() && fs::exists(path))
        {
            // Сообщение показывает пользователю путь к изменённой копии.
            auto message = b.o.text(L"Changes");
            message.replace(message.find(L"{0}"), 3, path.wstring());
            MessageBoxW(w, message.c_str(), L"Zyl", MB_OK);
        }
    }
    b.edits.clear();
}

static void UpdateSelectionCount(HWND window, const Options &options)
{
    // Групповые команды используют весь выбор, даже если фокус стоит на одной строке.
    auto count = ListView_GetSelectedCount(GetDlgItem(window, ID_LIST));
    // Подпись строки состояния учитывает выбранные строки.
    auto text = options.text(L"SelectionCount") + L": " + std::to_wstring(count);
    SendDlgItemMessageW(window, ID_STATUS, SB_SETTEXTW, 1, (LPARAM)text.c_str());
}


static void ApplyView(HWND w, Browser &b, ViewChange change, ArchiveRows rowsToShow)
{
    // Указатель различает даже записи с совпадающими путями. Виртуальные
    // папки пересоздаются при каждом запросе, для них нужен полный путь.
    std::unordered_set<const Entry *> selected;
    std::set<std::wstring> selectedFolders;
    HWND rows = GetDlgItem(w, ID_LIST);
    // Индекс относится к текущему представлению списка. Минус один означает отсутствие подходящей строки.
    for (int i = -1; (i = ListView_GetNextItem(rows, i, LVNI_SELECTED)) != -1;)
        if (size_t(i) < b.visible.size()) {
            const auto &row = b.visible[i];
            if (row.folder) selectedFolders.insert(b.viewRoot + row.name);
            else selected.insert(&row);
        }
    b.visible = std::move(rowsToShow);
    b.viewRoot = b.requestedRoot;
    if (!b.preview.empty()) {
        b.preview.clear();
        EnableWindow(rows, TRUE);
        EnableWindow(GetDlgItem(w, ID_SEARCH), TRUE);
        EnableWindow(GetDlgItem(w, ID_SEARCH_ALL), TRUE);
    }
    const auto query = WindowText(GetDlgItem(w, ID_SEARCH));
    // Дескриптор списка принадлежит окну просмотрщика.
    HWND list = GetDlgItem(w, ID_LIST);
    ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    // Число записей подставляется в переведённую строку.
    auto status = b.o.text(L"EntryCount");
    // Позиция подстановки определяется переводом.
    auto token = status.find(L"{0}");
    if (token != status.npos)
        status.replace(token, 3, std::to_wstring(b.visible.size()));
    if (b.visible.empty() && !query.empty())
        status = b.o.text(L"NoMatches");
    auto bar = GetDlgItem(w, ID_STATUS);
    SendMessageW(bar, SB_SETTEXTW, 0, (LPARAM)status.c_str());
    if (change == ViewChange::Archive)
    {
        // В строке состояния показываем размер самого архива.
        std::wstring archiveSize;
        if (!b.session.archive.empty())
        {
            // Буфер для форматированного системными средствами размера.
            wchar_t bytes[64];
            StrFormatByteSizeW(b.session.size, bytes, 64);
            archiveSize = b.o.text(L"Archive") + L": " + bytes;
        }
        // У каждой части строкового статуса своё назначение.
        SendMessageW(bar, SB_SETTEXTW, 2, (LPARAM)archiveSize.c_str());
        SetPropW(w, L"ZylArchive", (HANDLE)(INT_PTR)!b.session.archive.empty());
        for (auto [id, key] : {std::pair{ID_OPEN, b.session.archive.empty() ? L"Open" : L"ToolOpen"},
                               {ID_PACK, b.session.archive.empty() ? L"Create" : L"ToolCreate"},
                               {ID_FILE, L"ToolView"},
                               {ID_SAVE, L"ToolSave"},
                               {ID_EXTRACT, L"ToolExtract"},
                               {ID_TEST, L"ToolTest"}})
            SetDlgItemTextW(w, id, b.o.text(key).c_str());
        if (b.batchMode)
            SetDlgItemTextW(w, ID_SAVE, (b.o.text(L"ToolSave") + L" (" + std::to_wstring(b.pending.size()) + L")").c_str());
        EnableWindow(GetDlgItem(w, ID_BATCH), !b.readOnlyArchive() && !b.change);
    }
    if (change != ViewChange::Folder)
    {
        // Заголовок принадлежит самому ListView и живёт вместе с ним.
        auto header = ListView_GetHeader(list);
        // Индекс относится к текущему порядку элементов в представлении.
        for (int i = 0; i < 3; ++i)
        {
            // Сведения о колонке передаются стандартному контролу таблицы.
            HDITEMW col{};
            col.mask = HDI_FORMAT;
            Header_GetItem(header, i, &col);
            const int previous = col.fmt;
            col.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
            if (i == b.sortColumn)
                col.fmt |= b.descending ? HDF_SORTDOWN : HDF_SORTUP;
            if (previous != col.fmt) Header_SetItem(header, i, &col);
        }
    }
    ListView_SetItemCountEx(list, static_cast<int>(b.visible.size()), 0);
    if (!selected.empty() || !selectedFolders.empty()) {
        for (size_t i = 0; i < b.visible.size(); ++i) {
            const auto &row = b.visible[i];
            if (row.folder ? selectedFolders.contains(b.viewRoot + row.name) : selected.contains(&row))
                ListView_SetItemState(list, (int)i, LVIS_SELECTED, LVIS_SELECTED);
        }
    }
    if (!b.locate.empty()) {
        for (int i = 0; i < int(b.visible.size()); ++i) {
            const auto &row = b.visible[i];
            if ((row.folder ? b.folder + row.name : row.name) != b.locate) continue;
            ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_SetItemState(list, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(list, i, FALSE);
            break;
        }
        SetFocus(list);
        b.locate.clear();
    }
    UpdateSelectionCount(w, b.o);
    InvalidateRect(list, nullptr, TRUE);
    if (change == ViewChange::Archive || change == ViewChange::Folder)
    {
        // Путь для текущего действия сохраняется до обновления представления.
        auto path =
            b.session.archive.empty() ? b.o.text(L"Choose") : b.parentPath + b.session.archive.filename().wstring() + L"  /  " + b.folder;
        SetDlgItemTextW(w, ID_PATH, path.c_str());
    }
    if (change == ViewChange::Archive)
    {
        SetWindowTextW(w,
                       b.session.archive.empty() ? L"Zyl" : (b.session.archive.filename().wstring() + L" — Zyl").c_str());
        Welcome(w, b.session.archive.empty(), b.o);
        bool zip = !b.mismatchedType && !_wcsicmp(b.session.archive.extension().c_str(), L".zip");
        ShowWindow(GetDlgItem(w, ID_ENCODING), zip ? SW_SHOWNA : SW_HIDE);
        if (zip) SetDlgItemTextW(w, ID_ENCODING, EncodingCaption(b.session.codePage, b.session.autoEncoding, b.o).c_str());
        if (!b.session.archive.empty())
            LayoutArchive(w);
    }
    EnableWindow(GetDlgItem(w, ID_UP), b.depth || !b.folder.empty());
    EnableWindow(GetDlgItem(w, ID_OPEN), !b.depth);
    EnableWindow(GetDlgItem(w, ID_PACK), !b.depth);
    EnableWindow(GetDlgItem(w, ID_SFX), !b.depth && !b.session.archive.empty() && !b.change && b.pending.empty());
    EnableWindow(GetDlgItem(w, ID_EXTRACT), !b.session.archive.empty());
    EnableWindow(GetDlgItem(w, ID_ADD), !b.readOnlyArchive() && !b.change);
    EnableWindow(GetDlgItem(w, ID_DELETE), !b.readOnlyArchive() && !b.change && ListView_GetSelectedCount(list) > 0);
    EnableWindow(GetDlgItem(w, ID_SAVE), !b.readOnlyArchive() && !b.change && (b.batchMode ? !b.pending.empty() : SelectedEdit(w, b) != nullptr));
    EnableWindow(GetDlgItem(w, ID_FILE), ListView_GetNextItem(list, -1, LVNI_SELECTED) >= 0);
}

static constexpr UINT_PTR viewStatusTimer = 6;

static void Render(HWND w, Browser &b, ViewChange change = ViewChange::Archive)
{
    auto query = WindowText(GetDlgItem(w, ID_SEARCH));
    const bool global = !query.empty() && IsDlgButtonChecked(w, ID_SEARCH_ALL) == BST_CHECKED;
    b.requestedRoot = global ? L"" : b.folder;
    if (!b.viewTask) {
        ApplyView(w, b, change, b.index.rows(b.entries, b.requestedRoot, query, b.sortColumn, b.descending));
        return;
    }
    if (!b.preview.empty() && change == ViewChange::Archive) {
        EnableWindow(GetDlgItem(w, ID_SEARCH), TRUE);
        EnableWindow(GetDlgItem(w, ID_SEARCH_ALL), TRUE);
    }
    if (change != ViewChange::Folder) b.locate.clear();
    // При быстром вводе сохраняем необходимость обновить всё окно после смены архива.
    if (!GetPropW(w, L"ZylViewPending") || b.requestedChange != ViewChange::Archive)
        b.requestedChange = change;
    b.viewTask->submit(b.requestedRoot, std::move(query), b.sortColumn, b.descending);
    SetPropW(w, L"ZylViewPending", (HANDLE)1);
    // Для быстрых запросов не показываем промежуточное состояние.
    SetTimer(w, viewStatusTimer, 120, nullptr);
}

static void Labels(HWND w, Browser &b)
{
    for (auto [id, key] : {std::pair{ID_OPEN, L"Open"},
                           {ID_PACK, L"Create"},
                           {ID_PREF, L"Settings"},
                           {ID_ABOUT, L"About"},
                           {ID_HELP, L"HelpGuide"},
                           {ID_BATCH, L"BatchMode"},
                           {ID_SEARCH_ALL, L"SearchAll"},
                           {ID_EXTRACT, L"Extract"},
                           {ID_FILE, L"OpenFile"},
                           {ID_SAVE, L"Save"}})
        SetDlgItemTextW(w, id, b.o.text(key).c_str());
    SetPropW(w, L"ZylToolOptions", (HANDLE)&b.o);
    SetDlgItemTextW(w, ID_ADD, b.o.text(L"AddFiles").c_str());
    SetDlgItemTextW(w, ID_DELETE, b.o.text(L"RemoveEntries").c_str());
    SetDlgItemTextW(w, ID_PROPERTIES, b.o.text(L"Properties").c_str());
    SetDlgItemTextW(w, ID_UP, L"↑");
    SendDlgItemMessageW(w, ID_SEARCH, EM_SETCUEBANNER, TRUE, (LPARAM)b.o.text(IsDlgButtonChecked(w, ID_SEARCH_ALL) ? L"SearchGlobal" : L"Search").c_str());
    // Дескриптор списка принадлежит окну просмотрщика.
    auto list = GetDlgItem(w, ID_LIST);
    // Индекс относится к текущему порядку элементов в представлении.
    for (int i = 0; i < 3; ++i)
    {
        // Строка для интерфейса хранится в UTF-16.
        auto s = b.o.text(i == 2 ? L"Size" : i == 1 ? L"EntryType" : L"Name");
        // Сведения о колонке передаются стандартному контролу таблицы.
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_FMT | LVCF_SUBITEM;
        col.iSubItem = i;
        col.fmt = i == 2 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        col.pszText = s.data();
        if (Header_GetItemCount(ListView_GetHeader(list)) <= i)
            ListView_InsertColumn(list, i, &col);
        else
            ListView_SetColumn(list, i, &col);
    }
    ApplyTheme(w, b.o);
    // Цвет подложки должен совпадать с фоном списка.
    auto bg = IsDark(b.o) ? RGB(31, 34, 37) : GetSysColor(COLOR_WINDOW);
    ListView_SetBkColor(list, bg);
    ListView_SetTextBkColor(list, bg);
    ListView_SetTextColor(list, IsDark(b.o) ? RGB(243, 245, 246) : GetSysColor(COLOR_WINDOWTEXT));
}

static bool PasswordIssue(const std::exception &e)
{
    // Строка для интерфейса хранится в UTF-16.
    auto s = Wide(e.what());
    for (auto word :
         {L"password", L"decod", L"encrypt", L"checksum", L"data error", L"парол", L"break signal", L"header"})
        if (StrStrIW(s.c_str(), word))
            return true;
    return false;
}

static bool Ask(HWND w, Browser &b, std::wstring &password)
{
    // Состояние задания содержит снимок параметров и источник.
    Operation op;
    InitJob(op);
    op.options = b.o;
    if (!RequestPassword(w, op))
        return false;
    password = std::move(op.password);
    return true;
}

// Предварительные строки недоступны для действий до проверки всего каталога.
static void ShowPreview(HWND w, Browser &b, std::vector<Entry> entries)
{
    b.preview = std::move(entries);
    b.visible = ArchiveIndex(b.preview).rows(b.preview, L"", L"", 0, false);
    SetPropW(w, L"ZylArchive", (HANDLE)1);
    SetPropW(w, L"ZylViewPending", (HANDLE)1);
    Welcome(w, false, b.o);
    LayoutArchive(w);
    HWND list = GetDlgItem(w, ID_LIST);
    EnableWindow(list, FALSE);
    EnableWindow(GetDlgItem(w, ID_SEARCH), FALSE);
    EnableWindow(GetDlgItem(w, ID_SEARCH_ALL), FALSE);
    SendDlgItemMessageW(w, ID_STATUS, SB_SETTEXTW, 0, (LPARAM)b.o.text(L"Busy").c_str());
    ListView_SetItemCountEx(list, int(b.visible.size()), 0);
    UpdateWindow(list);
}

static void Load(HWND w, Browser &b, fs::path path, bool refresh = false, int page = -1)
{
    if (path.empty())
        return;
    if (!b.depth && !volumes::Base(path).empty()) {
        if (MessageBoxW(w, b.o.text(L"ExtractVolumes").c_str(), L"Zyl", MB_YESNO | MB_ICONQUESTION) == IDYES)
            StartProgress(w, b.o, L"extract", path);
        return;
    }
    // Новый сеанс заменяет текущий после успешного открытия.
    Session next;
    if (refresh)
        next.password = b.session.password;
    next.codePage = page >= 0 ? unsigned(page) : refresh ? b.session.codePage : 0;
    next.archive = fs::absolute(path);
    next.size = fs::file_size(next.archive);
    next.stamp = fs::last_write_time(next.archive);
    const auto suffix = next.archive.extension();
    const bool mismatch = (!_wcsicmp(suffix.c_str(), L".zip") || !_wcsicmp(suffix.c_str(), L".7z")) &&
                          !zyl::MatchesHeader(next.archive, suffix.c_str());
    for (;;)
    {
        try
        {
            // Исключение фоновой задачи становится доступно ожидающей стороне через future.
            Operation probe;
            InitJob(probe);
            CatalogPreview preview;
            auto early = preview.get_future();
            const bool firstOpen = b.session.archive.empty();
            auto task = std::async(std::launch::async, [&] {
                winrt::init_apartment();
                // Каталог становится доступным после окончания чтения.
                auto entries = Catalog(b.o, next.archive, next.password, next.codePage, &next.autoEncoding, probe.job.value, firstOpen ? &preview : nullptr);
                if (!mismatch && next.password.empty() && !_wcsicmp(next.archive.extension().c_str(), L".7z"))
                {
                    // Проверка признаков шифрования использует параметры открываемого архива.
                    probe.options = b.o;
                    probe.source = next.archive;
                    // Признаки защиты определяют необходимость запроса пароля.
                    auto encrypted = EncryptedMembers(probe);
                    for (auto &entry : entries)
                    {
                        // Имя используется в контексте текущей виртуальной папки.
                        auto name = entry.name;
                        std::replace(name.begin(), name.end(), L'\\', L'/');
                        entry.encrypted = encrypted.contains(name);
                    }
                }
                ArchiveIndex index(entries);
                return std::pair{std::move(entries), std::move(index)};
            });
            while (task.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready)
            {
                if (early.valid() && early.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                    ShowPreview(w, b, early.get());
                if (b.closePending) {
                    SetEvent(probe.cancel.value);
                    TerminateJobObject(probe.job.value, ERROR_CANCELLED);
                }
                // Обработка сообщений сохраняет отзывчивость интерфейса.
                MSG msg;
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    if (msg.message == WM_QUIT) {
                        SetEvent(probe.cancel.value);
                        TerminateJobObject(probe.job.value, ERROR_CANCELLED);
                        PostQuitMessage(static_cast<int>(msg.wParam));
                        return;
                    }
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }
            // Каталог становится доступным после окончания чтения.
            if (b.closePending) return;
            auto [entries, index] = task.get();
            if (entries.size() >= backgroundThreshold && early.valid() &&
                early.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                ShowPreview(w, b, early.get());
            if (!refresh) {
                if (!DiscardChanges(w, b.pending, b.o)) return;
                b.pending.clear();
                CloseEdits(w, b);
            }
            if (page >= 0) {
                // Папки и рабочие копии индексировались прежними именами.
                std::wstring folder;
                if (!b.folder.empty() && next.stamp == b.session.stamp && next.size == b.session.size &&
                    entries.size() == b.entries.size()) {
                    // Центральный каталог сохраняет порядок записей при смене кодировки.
                    const auto depth = std::count(b.folder.begin(), b.folder.end(), L'/');
                    for (size_t i = 0; i < entries.size(); ++i) {
                        if (!fs::path(b.entries[i].name).generic_wstring().starts_with(b.folder)) continue;
                        auto current = fs::path(entries[i].name).generic_wstring();
                        size_t end = 0;
                        for (int level = 0; level < depth; ++level) {
                            end = current.find(L'/', end);
                            if (end == current.npos) break;
                            ++end;
                        }
                        if (end != current.npos) folder = current.substr(0, end);
                        break;
                    }
                }
                CloseEdits(w, b);
                b.folder = std::move(folder);
                SetDlgItemTextW(w, ID_SEARCH, L"");
            }
            // Ссылки из строк и фоновой задачи относятся к прежнему массиву.
            b.viewTask.reset();
            if (b.preview.empty()) RemovePropW(w, L"ZylViewPending");
            b.locate.clear();
            if (b.preview.empty()) {
                ListView_SetItemCountEx(GetDlgItem(w, ID_LIST), 0, 0);
                b.visible = {};
            }
            b.mismatchedType = mismatch;
            b.session = std::move(next);
            b.entries = std::move(entries);
            b.index = std::move(index);
            if (b.entries.size() >= backgroundThreshold)
                b.viewTask = std::make_unique<ArchiveViewTask>(w, b.index, b.entries);
            break;
        }
        catch (const std::exception &e)
        {
            if (!b.preview.empty()) {
                RemovePropW(w, L"ZylViewPending");
                ApplyView(w, b, ViewChange::Archive, {});
                Layout(w);
            }
            if (!_wcsicmp(next.archive.extension().c_str(), L".cab")) throw;
            if (!_wcsicmp(next.archive.extension().c_str(), L".rar") && !StrStrIA(e.what(), "password") && !StrStrIA(e.what(), "encrypted")) throw;
            if (!b.depth && !refresh && !_wcsicmp(next.archive.extension().c_str(), L".zip") &&
                !StrStrIA(e.what(), "password") && !StrStrIA(e.what(), "encrypted")) {
                auto message = Wide(e.what()) + L"\n\n" + b.o.text(L"OfferRepair");
                if (MessageBoxW(w, message.c_str(), b.o.text(L"RepairZip").c_str(),
                                MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES)
                    StartProgress(w, b.o, L"repair", next.archive);
                return;
            }
            if (!PasswordIssue(e))
                throw;
            if (!Ask(w, b, next.password))
                return;
        }
    }
    if (!refresh)
    {
        b.folder.clear();
        SetDlgItemTextW(w, ID_SEARCH, L"");
    }
    Render(w, b);
}

static void RunBrowser(HWND owner, Browser &b, int show);

static void BrowseNested(HWND owner, const Browser &parent, const fs::path &file, const Entry &entry)
{
    Browser child;
    child.o = parent.o;
    child.depth = parent.depth + 1;
    child.parentPath = parent.parentPath + parent.session.archive.filename().wstring() + L"  /  ";
    auto directory = fs::path(entry.name).parent_path().generic_wstring();
    if (!directory.empty()) child.parentPath += directory + L"/";
    child.initial = file;
    RunBrowser(owner, child, SW_SHOWNORMAL);
}

static void Activate(HWND w, Browser &b, bool external)
{
    // Индекс относится к текущему представлению списка. Минус один означает отсутствие подходящей строки.
    int i = ListView_GetNextItem(GetDlgItem(w, ID_LIST), -1, LVNI_SELECTED);
    if (i < 0 || size_t(i) >= b.visible.size())
        return;
    // Строка относится к видимой части каталога.
    Entry e = b.visible[i];
    if (e.folder)
    {
        b.folder = b.viewRoot + e.name + L"/";
        SetDlgItemTextW(w, ID_SEARCH, L"");
        Render(w, b, ViewChange::Folder);
        return;
    }
    if (e.encrypted && b.session.password.empty() && !Ask(w, b, b.session.password))
        return;
    for (;;)
    {
        try
        {
            if (std::count_if(b.entries.begin(), b.entries.end(),
                              [&](const Entry &other) { return other.name == e.name; }) != 1)
                throw std::runtime_error(Utf8(b.o.text(L"Invalid")));
            if (!external) {
                PreviewMember(w, b.o, b.session, e, b.depth, [&](const fs::path &file) {
                    if (!b.closePending) BrowseNested(w, b, file, e);
                });
                SetFocus(GetDlgItem(w, ID_LIST));
                return;
            }
            // По имени записи ищем уже открытую рабочую копию.
            auto it = b.edits.find(e.name);
            if (it == b.edits.end())
            {
                // Сеанс связывает исходную запись и файл внешнего редактора.
                Session edit = b.session;
                edit.codePage = e.codePage;
                PrepareEntry(w, b.o, edit, e);
                it = b.edits.emplace(e.name, std::move(edit)).first;
            }
            // Рабочая копия сохраняет исходное расширение для запуска редактора.
            auto &file = it->second.file;
            if ((INT_PTR)ShellExecuteW(w, L"open", file.c_str(), nullptr, file.parent_path().c_str(), SW_SHOWNORMAL) <=
                32)
            {
                // Данные применяются к текущему сообщению интерфейса.
                auto m = b.o.text(L"FailedLaunch");
                m.replace(m.find(L"{0}"), 3, file.wstring());
                throw std::runtime_error(Utf8(m));
            }
            break;
        }
        catch (const std::exception &ex)
        {
            if (!PasswordIssue(ex))
                throw;
            b.session.password.clear();
            if (!Ask(w, b, b.session.password))
                return;
        }
    }
    Render(w, b);
}

static void BeginOperation(HWND w, Browser &b, const std::shared_ptr<Operation> &op)
{
    if (op->source == b.session.archive) op->codePage = b.entries.empty() ? b.session.codePage : b.entries.front().codePage;
    InitJob(*op);
    // Результат модального прогресса возвращается просмотрщику через future.
    std::packaged_task<int()> show([op] {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        // Системные классы контролов регистрируются до создания окна.
        INITCOMMONCONTROLSEX cc{sizeof(cc), ICC_PROGRESS_CLASS};
        InitCommonControlsEx(&cc);
        return ShowProgress(*op);
    });
    b.changed = show.get_future();
    b.progressThread = std::thread(std::move(show));
    b.change = op;
    SetTimer(w, 2, 100, nullptr);
    EnableWindow(GetDlgItem(w, ID_BATCH), FALSE);
    EnableWindow(GetDlgItem(w, ID_ADD), FALSE);
    EnableWindow(GetDlgItem(w, ID_DELETE), FALSE);
    EnableWindow(GetDlgItem(w, ID_SAVE), FALSE);
}

static void SavePending(HWND w, Browser &b, std::vector<PendingChange> changes)
{
    auto op = std::make_shared<Operation>();
    op->source = b.session.archive;
    op->archiveStamp = b.session.stamp;
    op->archiveSize = b.session.size;
    op->options = b.o;
    op->password = b.session.password;
    op->change = Operation::Change::Batch;
    op->batch = std::move(changes);
    BeginOperation(w, b, op);
}

// Явная замена или удаление папки имеет приоритет над копией из внешнего редактора.
static bool ConfirmClose(HWND w, Browser &b)
{
    auto changes = b.pending;
    bool stale = false;
    for (const auto &[name, edit] : b.edits) {
        if (!EntryModified(edit)) continue;
        auto member = fs::path(name).generic_wstring();
        bool covered = std::any_of(changes.begin(), changes.end(), [&](const PendingChange &item) {
            return item.member == member || member.starts_with(item.member + L"/");
        });
        if (covered) continue;
        changes.push_back({member, edit.file, true});
        stale |= edit.size != b.session.size || edit.stamp != b.session.stamp;
    }
    if (changes.empty()) return true;
    int choice = MessageBoxW(w, b.o.text(L"SaveOnClose").c_str(), b.session.archive.filename().c_str(),
                             MB_YESNOCANCEL | MB_ICONQUESTION);
    if (choice == IDNO) return true;
    if (choice != IDYES) return false;
    if (stale) throw std::runtime_error(Utf8(b.o.text(L"UpdateLocked")));
    SavePending(w, b, std::move(changes));
    b.closeAfterSave = true;
    return false;
}

static void BeginChange(HWND w, Browser &b, Operation::Change kind, std::vector<std::wstring> items,
                        std::wstring folder)
{
    if (b.change || items.empty() || b.session.archive.empty())
        return;
    if (b.batchMode) {
        auto updated = b.pending;
        for (const auto &item : items) {
            if (kind == Operation::Change::Delete)
                QueueChange(updated, {item, {}, false}, b.o);
            else {
                auto member = folder + fs::path(item).filename().wstring();
                auto existing = std::find_if(b.entries.begin(), b.entries.end(), [&](const Entry &e) {
                    return !e.folder && e.name == member;
                });
                bool replace = existing != b.entries.end();
                if (replace && MessageBoxW(w, (b.o.text(L"ConflictReplace") + L": " + member + L"?").c_str(),
                                            L"Zyl", MB_YESNO | MB_DEFBUTTON2) != IDYES) return;
                QueueChange(updated, {member, item, replace}, b.o);
            }
        }
        b.pending = std::move(updated);
        Render(w, b);
        return;
    }
    // Состояние задания содержит снимок параметров и источник.
    auto op = std::make_shared<Operation>();
    op->source = b.session.archive;
    op->password = b.session.password;
    op->options = b.o;
    op->change = kind;
    op->selected = std::move(items);
    op->folder = std::move(folder);
    BeginOperation(w, b, op);
}

static void ExtractNext(HWND w, Browser &b)
{
    auto op = std::make_shared<Operation>();
    op->options = b.o;
    op->source = b.extractQueue.front();
    b.extractQueue.pop_front();
    BeginOperation(w, b, op);
}

static void Receive(HWND w, Browser &b, std::vector<std::wstring> paths)
{
    if (paths.empty() || b.busy || b.change)
        return;
    if (b.session.archive.empty())
    {
        if (b.dropZone == DropZone::Extract)
        {
            // При перетаскивании всего набора достаточно одной части каждой серии.
            std::set<std::wstring> series;
            b.extractQueue.clear();
            for (auto &path : paths) {
                auto base = volumes::Base(path).wstring();
                if (!base.empty()) {
                    CharLowerBuffW(base.data(), static_cast<DWORD>(base.size()));
                    if (!series.insert(base).second) continue;
                }
                b.extractQueue.push_back(std::move(path));
            }
            ExtractNext(w, b);
        }
        else if (b.dropZone == DropZone::Pack)
        {
            auto op = std::make_shared<Operation>();
            op->options = b.o;
            op->create = true;
            op->source = paths.front();
            op->output = DropArchiveName(paths, b.o);
            if (paths.size() > 1) op->selected = std::move(paths);
            BeginOperation(w, b, op);
        }
        return;
    }
    if (b.readOnlyArchive()) return;
    BeginChange(w, b, Operation::Change::Add, std::move(paths), b.targetFolder.empty() ? b.folder : b.targetFolder);
}

static std::vector<std::wstring> SelectedNames(HWND w, const Browser &b)
{
    // Дескриптор списка принадлежит окну просмотрщика.
    auto list = GetDlgItem(w, ID_LIST);
    // Обработчик получает имена записей, а не нестабильные индексы строк.
    std::vector<std::wstring> names;
    // Индекс относится к текущему представлению списка. Минус один означает отсутствие подходящей строки.
    for (int i = -1; (i = ListView_GetNextItem(list, i, LVNI_SELECTED)) != -1;)
    {
        // Строка относится к видимой части каталога.
        auto &e = b.visible.at(i);
        names.push_back(e.folder ? b.viewRoot + e.name : e.name);
    }
    return names;
}

static void RemoveSelected(HWND w, Browser &b)
{
    // Обработчик получает имена записей, а не нестабильные индексы строк.
    auto names = SelectedNames(w, b);
    if (names.empty())
        return;
    // Подтверждение удаления содержит количество затронутых элементов.
    auto question = b.o.text(L"ConfirmRemove") + L" (" + std::to_wstring(names.size()) + L")";
    // Индекс относится к текущему порядку элементов в представлении.
    for (size_t i = 0; i < std::min<size_t>(names.size(), 5); ++i)
        question += L"\n" + names[i];
    if (!b.session.password.empty() ||
        std::any_of(b.entries.begin(), b.entries.end(), [](const Entry &e) { return e.encrypted; }))
        question += L"\n\n" + b.o.text(L"KeepEncryption");
    if (MessageBoxW(w, question.c_str(), b.o.text(L"RemoveEntries").c_str(),
                    MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES)
        BeginChange(w, b, Operation::Change::Delete, std::move(names), {});
}

static INT_PTR CALLBACK Proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    // Диалог заимствует состояние у вызывающего кода на время обработки сообщений.
    auto b = reinterpret_cast<Browser *>(GetWindowLongPtrW(w, DWLP_USER));
    try
    {
        if (msg == WM_INITDIALOG)
        {
            b = reinterpret_cast<Browser *>(lp);
            SetWindowLongPtrW(w, DWLP_USER, lp);
            ListView_SetExtendedListViewStyle(GetDlgItem(w, ID_LIST), LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT);
            SendMessageW(w, WM_SETICON, ICON_SMALL,
                         (LPARAM)LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(103)));
            HWND tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP |
                                       TTS_NOPREFIX, 0, 0, 0, 0, w, nullptr, GetModuleHandleW(nullptr), nullptr);
            TOOLINFOW tool{sizeof(tool)};
            tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
            tool.hwnd = w;
            tool.lpszText = LPSTR_TEXTCALLBACKW;
            SendMessageW(tip, TTM_SETMAXTIPWIDTH, 0, MulDiv(330, GetDpiForWindow(w), 96));
            for (int id : {ID_BATCH, ID_SEARCH, ID_SEARCH_FRAME, ID_SEARCH_ALL, ID_PREF, ID_HELP, ID_ABOUT})
            {
                tool.uId = reinterpret_cast<UINT_PTR>(GetDlgItem(w, id));
                SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
            }
            InitArchiveStatus(GetDlgItem(w, ID_STATUS));
            InitArchiveList(GetDlgItem(w, ID_LIST));
            RegisterArchiveDrop(
                w,
                [w, b](POINTL pt, bool active, bool archives) {
                    if (b->session.archive.empty() || b->dropZone != DropZone::Hidden)
                    {
                        b->dropArchives = archives;
                        b->dropZone = UpdateDropZones(w, pt, active && !b->busy && !b->change, archives, b->dropZone);
                        return b->dropZone == DropZone::Pack || b->dropZone == DropZone::Extract;
                    }
                    // Дескриптор списка принадлежит окну просмотрщика.
                    auto list = GetDlgItem(w, ID_LIST);
                    ListView_SetItemState(list, -1, 0, LVIS_DROPHILITED);
                    b->targetFolder.clear();
                    if (!active || b->busy || b->change)
                        return false;
                    // Координаты курсора определяют, на какую папку сброшены данные.
                    LVHITTESTINFO hit{};
                    hit.pt = {pt.x, pt.y};
                    ScreenToClient(list, &hit.pt);
                    // Попадание отсчитывается в клиентских координатах списка и может указывать на пустой фон.
                    int i = ListView_HitTest(list, &hit);
                    if (i >= 0 && size_t(i) < b->visible.size() && b->visible[i].folder)
                    {
                        b->targetFolder = b->viewRoot + b->visible[i].name + L"/";
                        ListView_SetItemState(list, i, LVIS_DROPHILITED, LVIS_DROPHILITED);
                    }
                    return true;
                },
                [w, b](auto paths) { Receive(w, *b, std::move(paths)); });
            // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
            auto font = CreateFontW(-MulDiv(23, GetDpiForWindow(w), 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI Variable Display");
            SendDlgItemMessageW(w, ID_WELCOME, WM_SETFONT, (WPARAM)font, 0);
            SendDlgItemMessageW(
                w, ID_BRAND, STM_SETICON,
                (WPARAM)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(103), IMAGE_ICON, 64, 64, LR_SHARED), 0);
            Labels(w, *b);
            Layout(w);
            Render(w, *b);
#ifndef ZYL_STORE_BUILD
            if (!b->depth && (b->initial.empty() || zylupdate::Managed(b->o.home))) SetTimer(w, 4, 1500, nullptr);
#endif
            PostMessageW(w, WM_APP, 0, 0);
            return TRUE;
        }
        if (!b)
            return FALSE;
        if (msg == WM_TIMER && wp == viewStatusTimer) {
            KillTimer(w, viewStatusTimer);
            if (GetPropW(w, L"ZylViewPending"))
                SendDlgItemMessageW(w, ID_STATUS, SB_SETTEXTW, 0, (LPARAM)b->o.text(L"Busy").c_str());
            return TRUE;
        }
        if (msg == ArchiveViewTask::completed) {
            if (!b->viewTask) return TRUE;
            std::optional<ArchiveRows> rows;
            try {
                rows = b->viewTask->take();
            } catch (...) {
                RemovePropW(w, L"ZylViewPending");
                ApplyView(w, *b, ViewChange::Archive, {});
                throw;
            }
            if (rows) {
                KillTimer(w, viewStatusTimer);
                ApplyView(w, *b, b->requestedChange, std::move(*rows));
                RemovePropW(w, L"ZylViewPending");
            }
            return TRUE;
        }
        if (msg == WM_TIMER && wp == 4 && !b->busy && !b->change && !b->closing && IsWindowEnabled(w)) {
            KillTimer(w, 4);
            if (zylupdate::Managed(b->o.home)) { zylupdate::Request(b->o.home); return TRUE; }
            if (!b->updates.lookup.valid()) b->updates.StartAutomatic(b->o);
            if (b->updates.lookup.valid()) {
                b->busy = true;
                b->updates.Check(w, b->o, false);
                b->busy = false;
                if (b->updates.lookup.valid()) SetTimer(w, 4, 500, nullptr);
            }
            return TRUE;
        }
        if (msg == WM_DRAWITEM && (wp == ID_ENCODING || wp == ID_SEARCH_FRAME)) {
            DrawViewerField(w, *reinterpret_cast<DRAWITEMSTRUCT *>(lp));
            return TRUE;
        }
        if (msg == WM_DRAWITEM && wp >= ID_SEP1 && wp <= ID_SEP4) {
            const auto &item = *reinterpret_cast<DRAWITEMSTRUCT *>(lp);
            SetDCBrushColor(item.hDC, GetPropW(w, L"ZylHC") ? GetSysColor(COLOR_WINDOWTEXT) :
                                      IsDark(b->o) ? RGB(105,106,109) : RGB(158,160,164));
            FillRect(item.hDC, &item.rcItem, (HBRUSH)GetStockObject(DC_BRUSH));
            return TRUE;
        }
        if (msg == WM_DRAWITEM && wp == ID_DROP_ZONES)
        {
            PaintDropZones(w, *(DRAWITEMSTRUCT *)lp, b->o, b->dropZone, b->dropArchives);
            return TRUE;
        }
        if (msg == WM_GETMINMAXINFO)
        {
            // Данные применяются к текущему сообщению интерфейса.
            auto m = (MINMAXINFO *)lp;
            m->ptMinTrackSize = {MulDiv(650, GetDpiForWindow(w), 96), MulDiv(330, GetDpiForWindow(w), 96)};
            return TRUE;
        }
        if (msg == WM_SIZE)
        {
            if (wp != SIZE_MINIMIZED) Layout(w);

            return TRUE;
        }
        if (msg == WM_SETTINGCHANGE || msg == WM_DWMCOLORIZATIONCOLORCHANGED || msg == WM_THEMECHANGED)
        {
            if (msg != WM_THEMECHANGED)
            {
                Labels(w, *b);
                Render(w, *b);
            }
            return FALSE;
        }
        if (msg == WM_CONTEXTMENU && (HWND)wp == GetDlgItem(w, ID_LIST) && !b->busy)
        {
            ShowArchiveMenu(w, {(short)LOWORD(lp), (short)HIWORD(lp)}, b->o, b->visible, !b->depth);
            return TRUE;
        }
        if (PaintArchivePopup(w, msg, lp))
            return TRUE;
        // Результат общего обработчика возвращается диалоговой процедуре.
        if (auto color = Palette(w, msg, wp, lp))
            return color;
        if (msg == WM_NOTIFY)
        {
            // Заголовок уведомления сообщает, какой контрол его отправил.
            auto *hdr = (NMHDR *)lp;
            if (hdr->code == TTN_GETDISPINFOW && (hdr->idFrom == (UINT_PTR)GetDlgItem(w, ID_SEARCH) ||
                hdr->idFrom == (UINT_PTR)GetDlgItem(w, ID_SEARCH_FRAME) || hdr->idFrom == (UINT_PTR)GetDlgItem(w, ID_SEARCH_ALL))) {
                auto tip = reinterpret_cast<NMTTDISPINFOW *>(lp);
                tip->lpszText = b->o.strings.at(L"SearchHint").data();
                return TRUE;
            }
            if (hdr->code == TTN_GETDISPINFOW && hdr->idFrom == (UINT_PTR)GetDlgItem(w, ID_BATCH)) {
                auto tip = reinterpret_cast<NMTTDISPINFOW *>(lp);
                tip->lpszText = b->o.strings.at(L"BatchHint").data();
                return TRUE;
            }
            if (hdr->code == TTN_GETDISPINFOW && (hdr->idFrom == (UINT_PTR)GetDlgItem(w, ID_PREF) ||
                hdr->idFrom == (UINT_PTR)GetDlgItem(w, ID_HELP) || hdr->idFrom == (UINT_PTR)GetDlgItem(w, ID_ABOUT)))
            {
                auto *tip = reinterpret_cast<NMTTDISPINFOW *>(lp);
                GetWindowTextW(reinterpret_cast<HWND>(hdr->idFrom), tip->szText, ARRAYSIZE(tip->szText));
                return TRUE;
            }
            if (hdr->idFrom != ID_LIST)
                return FALSE;
            if (hdr->code == LVN_BEGINDRAG && !GetPropW(w, L"ZylViewPending") && !b->busy && !b->change && !b->exporting)
            {
                // Дескриптор списка принадлежит окну просмотрщика.
                auto list = hdr->hwndFrom;
                // Обработчик получает имена записей, а не нестабильные индексы строк.
                std::vector<std::wstring> names;
                // Признаки защиты определяют необходимость запроса пароля.
                bool encrypted = false;
                // Индекс относится к текущему представлению списка. Минус один означает отсутствие подходящей строки.
                for (int i = -1; (i = ListView_GetNextItem(list, i, LVNI_SELECTED)) != -1;)
                {
                    // Строка относится к видимой части каталога.
                    auto &e = b->visible.at(i);
                    names.push_back(e.folder ? b->viewRoot + e.name : e.name);
                }
                for (auto &e : b->entries)
                    if (e.encrypted)
                    {
                        // Имя используется в контексте текущей виртуальной папки.
                        auto name = e.name;
                        std::replace(name.begin(), name.end(), L'\\', L'/');
                        for (auto &sel : names)
                            if (name == sel || name.starts_with(sel + L"/"))
                                encrypted = true;
                    }
                if (encrypted && b->session.password.empty() && !Ask(w, *b, b->session.password))
                    return TRUE;
                if (names.empty())
                    return TRUE;
                // Проводник может хранить COM-объект после копирования. Блокировка нужна лишь до конца передачи.
                Handle exportLock(CreateFileW(b->session.archive.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                              OPEN_EXISTING, 0, nullptr));
                winrt::check_bool(exportLock.value != INVALID_HANDLE_VALUE);
                // Оболочка получит описатели и потоки выбранных записей.
                winrt::com_ptr<IDataObject> data;
                winrt::check_hresult(CreateArchiveExport(b->o, b->session, b->entries, b->viewRoot, names, data.put()));
                // Итоговый эффект заполняет принимающая сторона OLE.
                DWORD effect = 0;
                // Результат различает завершённое перетаскивание и отказ.
                auto hr = SHDoDragDrop(w, data.get(), nullptr, DROPEFFECT_COPY, &effect);
                winrt::check_hresult(hr);
                // Интерфейс сообщает, продолжил ли получатель чтение в фоне.
                auto async = data.as<IDataObjectAsyncCapability>();
                // Архив остаётся заблокированным на время асинхронного экспорта.
                BOOL active = FALSE;
                async->InOperation(&active);
                if (active)
                {
                    b->exportLock.value = std::exchange(exportLock.value, nullptr);
                    b->exporting = async;
                    SetTimer(w, 3, 150, nullptr);
                }
                return TRUE;
            }
            if (hdr->code == LVN_COLUMNCLICK && !b->busy && b->preview.empty())
            {
                // Сведения о колонке передаются стандартному контролу таблицы.
                int col = ((NMLISTVIEW *)lp)->iSubItem;
                b->descending = (col == b->sortColumn) && !b->descending;
                b->sortColumn = col;
                Render(w, *b, ViewChange::Sort);
                return TRUE;
            }
            if (hdr->code == NM_CUSTOMDRAW)
            {
                // ListView запрашивает пользовательскую отрисовку отдельной стадии.
                auto &d = *(NMLVCUSTOMDRAW *)lp;
                if (d.nmcd.dwDrawStage == CDDS_PREPAINT)
                {
                    SetWindowLongPtrW(w, DWLP_MSGRESULT, CDRF_NOTIFYITEMDRAW);
                    return TRUE;
                }
                if (d.nmcd.dwDrawStage == CDDS_ITEMPREPAINT && d.nmcd.dwItemSpec < b->visible.size() &&
                    DrawArchiveSelection(w, d, b->visible[d.nmcd.dwItemSpec], b->o, b->viewRoot.size()))
                {
                    SetWindowLongPtrW(w, DWLP_MSGRESULT, CDRF_SKIPDEFAULT);
                    return TRUE;
                }
            }
            if (hdr->code == LVN_GETDISPINFOW)
            {
                // Владелец виртуального списка заполняет только запрошенные поля.
                auto &item = ((NMLVDISPINFOW *)lp)->item;
                if (item.iItem < 0 || size_t(item.iItem) >= b->visible.size())
                    return FALSE;
                // Индекс из уведомления адресует текущий отсортированный список.
                auto &entry = b->visible[item.iItem];
                if (item.mask & LVIF_IMAGE)
                    item.iImage = FileAppearance(entry).icon;
                if (item.mask & LVIF_TEXT)
                {
                    // Буфер предназначен для человекочитаемого размера записи.
                    wchar_t size[64]{};
                    StrFormatByteSizeW(entry.size, size, 64);
                    // Имя используется в контексте текущей виртуальной папки.
                    auto name = entry.folder ? entry.name : entry.name.substr(b->viewRoot.size());
                    lstrcpynW(item.pszText,
                              item.iSubItem == 2 ? (entry.folder ? L"" : size)
                              : item.iSubItem == 1
                                  ? (entry.folder ? b->o.text(L"Folder") : FileAppearance(entry).type).c_str()
                                  : name.c_str(),
                              item.cchTextMax);
                }
                return TRUE;
            }
            if (hdr->code == LVN_ITEMCHANGED || hdr->code == LVN_ODSTATECHANGED)
            {
                UpdateSelectionCount(w, b->o);
                EnableWindow(GetDlgItem(w, ID_DELETE), !b->readOnlyArchive() && !b->change && ListView_GetSelectedCount(hdr->hwndFrom) > 0);
                EnableWindow(GetDlgItem(w, ID_SAVE), !b->readOnlyArchive() && !b->change && (b->batchMode ? !b->pending.empty() : SelectedEdit(w, *b) != nullptr));
                EnableWindow(GetDlgItem(w, ID_FILE), ListView_GetNextItem(hdr->hwndFrom, -1, LVNI_SELECTED) >= 0);
            }
            if (hdr->code == NM_DBLCLK || hdr->code == NM_RETURN)
                PostMessageW(w, WM_COMMAND, ID_FILE, 0);
            return FALSE;
        }
        if (msg == WM_DROPFILES)
        {
            // Дескриптор передан системой вместе с WM_DROPFILES.
            HDROP drop = (HDROP)wp;
            // Файловые пути копируются до завершения обработки перетаскивания.
            auto paths = ReadDrop(drop);
            POINT point{};
            DragQueryPoint(drop, &point);
            DragFinish(drop);
            if (b->session.archive.empty())
            {
                RECT bounds{};
                GetClientRect(w, &bounds);
                bool archives = std::all_of(paths.begin(), paths.end(), IsDroppedArchive);
                b->dropZone = HitDropZone(point.x, bounds.right, archives);
            }
            Receive(w, *b, std::move(paths));
            b->dropZone = DropZone::Hidden;
            return TRUE;
        }
        if (msg == WM_TIMER && wp == 3 && b->exporting)
        {
            // Архив остаётся заблокированным на время асинхронного экспорта.
            BOOL active = FALSE;
            b->exporting->InOperation(&active);
            if (!active)
            {
                b->exportLock.reset();
                b->exporting = nullptr;
                KillTimer(w, 3);
                if (b->closing)
                    PostMessageW(w, WM_CLOSE, 0, 0);
            }
            return TRUE;
        }
        if (msg == WM_TIMER && wp == 2 && b->change && !b->busy &&
            b->changed.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            KillTimer(w, 2);
            // Состояние задания содержит снимок параметров и источник.
            auto op = std::move(b->change);
            b->progressThread.join();
            // Код фонового задания определяет, нужно ли перечитать архив.
            int result = b->changed.get();
            b->busy = true;
            if (op->change == Operation::Change::Batch) {
                const bool saved = !op->published.empty();
                if (saved) b->pending.clear();
                if (b->closeAfterSave) {
                    b->closeAfterSave = false;
                    b->closeApproved = saved && !b->reviewAfterSave;
                    b->closing = saved;
                    b->reviewAfterSave = false;
                }
            }
            if (!result && (!b->closing || !b->closeApproved) && op->source == b->session.archive)
            {
                b->session.password = op->password;
                if (op->extractSelection)
                    Render(w, *b);
                else
                    Load(w, *b, op->source, true);
            }
            else
                Render(w, *b);
            b->busy = false;
            if (b->closing || result == 2)
                b->extractQueue.clear();
            else if (!b->extractQueue.empty())
                ExtractNext(w, *b);
            if (b->closing)
                PostMessageW(w, WM_CLOSE, 0, 0);
            return TRUE;
        }
        // Вложенный цикл чтения каталога может получить запрос закрытия до готовности окна.
        if (msg == WM_TIMER && wp == 5) {
            if (!b->busy && IsWindowEnabled(w)) {
                KillTimer(w, 5);
                b->closePending = false;
                PostMessageW(w, WM_CLOSE, 0, 0);
            }
            return TRUE;
        }
        if (b->busy) {
            if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
                b->closePending = true;
                SetTimer(w, 5, 50, nullptr);
                return TRUE;
            }
            return msg == WM_COMMAND;
        }
        if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL))
        {
            if (b->exporting)
            {
                if (MessageBoxW(w, b->o.text(L"CloseDuringExport").c_str(), L"Zyl",
                                MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
                    return TRUE;
                // Получатель может исчезнуть, не вызвав EndOperation. Пользователь отменил передачу.
                b->exporting->EndOperation(E_ABORT, nullptr, DROPEFFECT_NONE);
                CoDisconnectObject(b->exporting.get(), 0);
                b->exporting = nullptr;
                b->exportLock.reset();
                KillTimer(w, 3);
            }
            if (b->change)
            {
                if (b->change->change == Operation::Change::Batch) {
                    if (!b->closeAfterSave) b->reviewAfterSave = true;
                    b->closeAfterSave = true;
                    return TRUE;
                }
                b->closing = true;
                SetEvent(b->change->cancel.value);
                TerminateJobObject(b->change->job.value, ERROR_CANCELLED);
                // Состояние окна прогресса запрашивается перед взаимодействием с ним.
                if (HWND dialog = b->change->dialog)
                {
                    // Модальный запрос может быть активнее самого окна прогресса.
                    auto popup = GetLastActivePopup(dialog);
                    if (popup != dialog)
                        PostMessageW(popup, WM_CLOSE, 0, 0);
                    PostMessageW(dialog, WM_CLOSE, 0, 0);
                }
                return TRUE;
            }
            b->closing = false;
            b->busy = true;
            const bool close = b->closeApproved || ConfirmClose(w, *b);
            b->busy = false;
            if (!close) return TRUE;
            CloseEdits(w, *b, false);
            DestroyWindow(w);
            return TRUE;
        }
        if (msg == WM_DESTROY)
        {
            b->viewTask.reset();
            RemovePropW(w, L"ZylViewPending");
            RevokeDragDrop(w);
            DeleteObject(RemovePropW(w, L"ZylToolFont"));
            DeleteObject(RemovePropW(w, L"ZylToolLabel"));
            DeleteObject((HFONT)SendDlgItemMessageW(w, ID_WELCOME, WM_GETFONT, 0, 0));
            if (b->depth) PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
            else PostQuitMessage(0);
            return TRUE;
        }
        if (msg != WM_COMMAND && msg != WM_APP)
            return FALSE;
        // Видимые строки могут относиться к предыдущему запросу. Не передаём
        // их в команды, пока новый результат не заменил представление.
        if (msg == WM_COMMAND && GetPropW(w, L"ZylViewPending")) {
            switch (LOWORD(wp)) {
            case ID_DELETE: case ID_FILE: case ID_EXTERNAL: case ID_EXTRACT_SELECTED: case ID_RENAME:
            case ID_QUEUE_EDIT: case ID_REPLACE_ENTRY: case ID_LOCATE: case ID_SELECT_ALL:
                return TRUE;
            }
        }
        if (msg == WM_COMMAND && b->depth) {
            switch (LOWORD(wp)) {
            case ID_OPEN: case ID_PACK: case ID_EXTERNAL: case ID_SFX: return TRUE;
            }
        }
        if (msg == WM_COMMAND && b->readOnlyArchive()) {
            switch (LOWORD(wp)) {
            case ID_ADD: case ID_DELETE: case ID_RENAME: case ID_REPLACE_ENTRY:
            case ID_QUEUE_EDIT: case ID_SAVE: case ID_BATCH: return TRUE;
            }
        }
        b->busy = true;
        if (msg == WM_APP) {
            Load(w, *b, b->initial);
            if (b->depth && b->session.archive.empty()) PostMessageW(w, WM_CLOSE, 0, 0);
        }
        else
            switch (LOWORD(wp))
            {
            case ID_OPEN:
                if (b->change) break;
                Load(w, *b, Pick(w, false, true));
                break;
            case ID_SFX: {
                if (!IsWindowEnabled(GetDlgItem(w, ID_SFX)) || b->session.archive.empty()) break;
                auto secret = b->session.password;
                if (secret.empty() && std::any_of(b->entries.begin(), b->entries.end(), [](const Entry &e) { return e.encrypted; }) && !Ask(w, *b, secret)) break;
                StartSfx(b->o, {b->session.archive.wstring()}, true, b->session.codePage, secret);
                break;
            }
            case ID_PACK:
                if (!b->change) {
                    const auto saved = ComposeArchive(w, b->o);
                    if (!saved.empty() && volumes::Base(saved).empty() && b->session.archive.empty()) Load(w, *b, saved);
                }
                break;
            case ID_MORE:
                ShowMoreTools(w);
                break;
            case ID_BATCH:
                if (b->change || (b->batchMode && !DiscardChanges(w, b->pending, b->o))) {
                    CheckDlgButton(w, ID_BATCH, b->batchMode ? BST_CHECKED : BST_UNCHECKED);
                    break;
                }
                b->batchMode = IsDlgButtonChecked(w, ID_BATCH) == BST_CHECKED;
                b->pending.clear();
                Render(w, *b);
                break;
            case ID_REVIEW:
                ReviewChanges(w, b->pending, b->o);
                break;
            case ID_QUEUE_EDIT:
            case ID_REPLACE_ENTRY: {
                int i = ListView_GetNextItem(GetDlgItem(w, ID_LIST), -1, LVNI_SELECTED);
                if (!b->batchMode || b->change || i < 0 || b->visible.at(i).folder) break;
                auto edit = SelectedEdit(w, *b);
                auto file = LOWORD(wp) == ID_REPLACE_ENTRY ? Pick(w, false, false) : edit ? edit->file : fs::path{};
                if (!file.empty()) {
                    QueueChange(b->pending, {b->visible[i].name, file, true}, b->o);
                    Render(w, *b);
                }
                break;
            }
            case ID_HELP: {
                auto path = b->o.home / L"help" / (Wide(b->o.language) + L".html");
                ShellExecuteW(w, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                break;
            }
#ifndef ZYL_STORE_BUILD
            case ID_CHECK_UPDATE:
                KillTimer(w, 4);
                if (zylupdate::Managed(b->o.home)) {
                    zylupdate::Request(b->o.home,true);
                    MessageBoxW(w,b->o.text(L"BackgroundCheck").c_str(),L"Zyl",MB_ICONINFORMATION);
                } else b->updates.Check(w, b->o, true);
                break;
#endif
            case ID_ABOUT:
                ShowAbout(w, b->o);
                break;
            case ID_PREF:
                Settings(w, b->o);
                Labels(w, *b);
                Render(w, *b);
                break;
            case ID_PROPERTIES: {
                // ShellExecuteEx получает команду и владельца диалога.
                SHELLEXECUTEINFOW info{sizeof(info)};
                info.fMask = SEE_MASK_INVOKEIDLIST;
                info.hwnd = w;
                info.lpVerb = L"properties";
                info.lpFile = b->session.archive.c_str();
                info.nShow = SW_SHOWNORMAL;
                winrt::check_bool(ShellExecuteExW(&info));
                break;
            }
            case ID_ADD:
                if (!b->change)
                    BeginChange(w, *b, Operation::Change::Add, PickInputs(w), b->folder);
                break;
            case ID_SELECT_ALL:
                ListView_SetItemState(GetDlgItem(w, ID_LIST), -1, LVIS_SELECTED, LVIS_SELECTED);
                break;
            case ID_EXTRACT_SELECTED: {
                // Обработчик получает имена записей, а не нестабильные индексы строк.
                auto names = SelectedNames(w, *b);
                if (b->change || names.empty())
                    break;
                // Выбранная пользователем папка становится корнем выборочной распаковки.
                auto destination = Pick(w, true, false);
                if (!destination.empty())
                    BeginOperation(w, *b, PlanSelection(b->o, b->session, b->entries, b->viewRoot, names, destination));
                break;
            }
            case ID_ENCODING: {
                if (b->change || b->exporting || _wcsicmp(b->session.archive.extension().c_str(), L".zip")) break;
                auto page = PickEncoding(w, b->session.codePage, b->session.autoEncoding, b->o);
                if (page == b->session.codePage) break;
                if (!b->pending.empty() || std::any_of(b->edits.begin(), b->edits.end(),
                        [](const auto &edit) { return EntryModified(edit.second); })) {
                    MessageBoxW(w, b->o.text(L"SaveBeforeEncoding").c_str(), L"Zyl", MB_ICONINFORMATION);
                    break;
                }
                Load(w, *b, b->session.archive, true, page);
                break;
            }
            case ID_RENAME: {
                if (b->change || b->exporting) break;
                auto names = SelectedNames(w, *b);
                if (names.size() != 1) break;
                auto from = fs::path(names.front());
                auto leaf = PickMemberName(w, b->o, from.filename().wstring());
                if (leaf.empty() || leaf == from.filename().wstring()) break;
                PendingChange rename{from.generic_wstring(), {}, false, (from.parent_path()/leaf).generic_wstring()};
                if (b->batchMode) {
                    QueueChange(b->pending, std::move(rename), b->o);
                    Render(w, *b);
                } else SavePending(w, *b, {std::move(rename)});
                break;
            }
            case ID_DELETE:
                if (!b->change)
                    RemoveSelected(w, *b);
                break;
            case ID_TEST:
                if (!b->depth) {
                    StartProgress(w, b->o, L"test", b->session.archive, {}, b->session.password);
                    break;
                }
                [[fallthrough]];
            case ID_EXTRACT:
                if (!b->change) {
                    auto op = std::make_shared<Operation>();
                    op->source = b->session.archive;
                    op->password = b->session.password;
                    op->options = b->o;
                    op->test = LOWORD(wp) == ID_TEST;
                    if (b->depth && !op->test) {
                        auto destination = Pick(w, true, false);
                        if (destination.empty()) break;
                        op->output = destination / op->source.filename();
                    }
                    BeginOperation(w, *b, op);
                }
                break;
            case ID_FILE:
            case ID_EXTERNAL:
                Activate(w, *b, LOWORD(wp) == ID_EXTERNAL);
                break;
            case ID_SAVE:
                if (b->batchMode) {
                    if (b->change || b->pending.empty()) break;
                    SavePending(w, *b, b->pending);
                    break;
                }
                // Сеанс связывает исходную запись и файл внешнего редактора.
                if (auto edit = SelectedEdit(w, *b);
                    edit && MessageBoxW(w, b->o.text(L"Confirm").c_str(), L"Zyl", MB_YESNO | MB_ICONQUESTION) == IDYES)
                {
                    auto previousStamp = edit->stamp;
                    auto previousSize = edit->size;
                    SaveEntry(w, b->o, *edit);
                    if (previousStamp != edit->stamp || previousSize != edit->size) {
                        b->session.stamp = edit->stamp;
                        b->session.size = edit->size;
                    }
                }
                break;
            case ID_UP:
                if (b->depth && b->folder.empty()) {
                    PostMessageW(w, WM_CLOSE, 0, 0);
                    break;
                }
                if (!b->folder.empty())
                {
                    // При переходе вверх завершающий слеш сначала отбрасывается.
                    auto p = b->folder.substr(0, b->folder.size() - 1);
                    b->folder = p.substr(0, p.find_last_of(L'/') + 1);
                    SetDlgItemTextW(w, ID_SEARCH, L"");
                    Render(w, *b, ViewChange::Folder);
                }
                break;
            case ID_LOCATE: {
                auto names = SelectedNames(w, *b);
                if (names.size() != 1) break;
                auto name = names.front();
                std::replace(name.begin(), name.end(), L'\\', L'/');
                b->locate = names.front();
                b->folder = name.substr(0, name.find_last_of(L'/') + 1);
                SetDlgItemTextW(w, ID_SEARCH, L"");
                Render(w, *b, ViewChange::Folder);
                break;
            }
            case ID_SEARCH_ALL:
                SendDlgItemMessageW(w, ID_SEARCH, EM_SETCUEBANNER, TRUE, (LPARAM)b->o.text(
                    IsDlgButtonChecked(w, ID_SEARCH_ALL) ? L"SearchGlobal" : L"Search").c_str());
                Render(w, *b, ViewChange::Search);
                SetFocus(GetDlgItem(w, ID_SEARCH));
                break;
            case ID_SEARCH_FRAME:
                SetFocus(GetDlgItem(w, ID_SEARCH));
                break;
            case ID_SEARCH:
                if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS)
                    InvalidateRect(GetDlgItem(w, ID_SEARCH_FRAME), nullptr, FALSE);
                if (HIWORD(wp) == EN_CHANGE)
                    Render(w, *b, ViewChange::Search);
                break;
            }
        b->busy = false;
        return TRUE;
    }
    catch (const winrt::hresult_error &e)
    {
        if (b)
            b->busy = false;
        MessageBoxW(w, e.message().c_str(), L"Zyl", MB_ICONERROR);
        if (b && b->depth && b->session.archive.empty()) PostMessageW(w, WM_CLOSE, 0, 0);
        return TRUE;
    }
    catch (const std::exception &ex)
    {
        if (b)
            b->busy = false;
        MessageBoxW(w, Wide(ex.what()).c_str(), L"Zyl", MB_ICONERROR);
        if (b && b->depth && b->session.archive.empty()) PostMessageW(w, WM_CLOSE, 0, 0);
        return TRUE;
    }
}

// Дочернее окно сохраняет родительский список, выделение и поисковый запрос.
static void RunBrowser(HWND owner, Browser &b, int show)
{
    // Нативный диалог выступает главным окном приложения.
    HWND w = CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_MAIN), owner, Proc, (LPARAM)&b);
    winrt::check_bool(w != nullptr);
    if (owner) EnableWindow(owner, FALSE);
    ShowWindow(w, show);
    UpdateWindow(w);
    // Обработка сообщений сохраняет отзывчивость интерфейса.
    MSG msg;
    while (IsWindow(w) && GetMessageW(&msg, nullptr, 0, 0) > 0)
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_SPACE && msg.hwnd == GetDlgItem(w, ID_LIST) &&
            GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_SHIFT) >= 0)
        {
            // Удержание пробела не должно повторно открывать закрытый просмотр.
            if (!(msg.lParam & (1L << 30)) && !b.busy) {
                const int row = ListView_GetNextItem(msg.hwnd, -1, LVNI_SELECTED);
                if (row >= 0 && size_t(row) < b.visible.size() && !b.visible[row].folder)
                    PostMessageW(w, WM_COMMAND, ID_FILE, 0);
            }
        }
        else if (msg.message == WM_KEYDOWN && msg.wParam == VK_F1) {
            auto help = b.o.home / L"help" / (Wide(b.o.language) + L".html");
            ShellExecuteW(w,L"open",help.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        }
        else if (msg.message == WM_KEYDOWN && msg.wParam == 'F' && GetKeyState(VK_CONTROL) < 0 &&
                 IsWindowVisible(GetDlgItem(w, ID_SEARCH)) && IsWindowEnabled(w))
        {
            CheckDlgButton(w, ID_SEARCH_ALL, GetKeyState(VK_SHIFT) < 0 ? BST_CHECKED : BST_UNCHECKED);
            SendMessageW(w, WM_COMMAND, ID_SEARCH_ALL, 0);
            SendDlgItemMessageW(w, ID_SEARCH, EM_SETSEL, 0, -1);
        }
        else if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && GetFocus() == GetDlgItem(w, ID_SEARCH))
        {
            SetDlgItemTextW(w, ID_SEARCH, L"");
            SetFocus(GetDlgItem(w, ID_LIST));
        }
        else if (msg.message == WM_KEYDOWN && msg.wParam == VK_BACK && GetFocus() == GetDlgItem(w, ID_LIST))
            PostMessageW(w, WM_COMMAND, ID_UP, 0);
        else if (msg.message == WM_KEYDOWN && msg.wParam == VK_F2 && GetFocus() == GetDlgItem(w, ID_LIST))
            PostMessageW(w, WM_COMMAND, ID_RENAME, 0);
        else if (msg.message == WM_KEYDOWN && msg.wParam == VK_DELETE && GetFocus() == GetDlgItem(w, ID_LIST))
        {
            PostMessageW(w, WM_COMMAND, ID_DELETE, 0);
        }
        else if (msg.message == WM_KEYDOWN && msg.wParam == 'O' && GetKeyState(VK_CONTROL) < 0)
        {
            PostMessageW(w, WM_COMMAND, ID_OPEN, 0);
        }
        else if (msg.message == WM_SYSKEYDOWN && msg.wParam == VK_RETURN && !b.session.archive.empty())
        {
            PostMessageW(w, WM_COMMAND, ID_PROPERTIES, 0);
        }
        else if (!IsDialogMessageW(w, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    if (owner) {
        EnableWindow(owner, TRUE);
        SetActiveWindow(owner);
        SetFocus(GetDlgItem(owner, ID_LIST));
    }
}

int WINAPI wWinMain(HINSTANCE h, HINSTANCE, PWSTR, int show)
{
    try
    {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        // Системные классы контролов регистрируются до создания окна.
        INITCOMMONCONTROLSEX cc{sizeof(cc),
                                ICC_TAB_CLASSES | ICC_LINK_CLASS | ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&cc);
        winrt::check_hresult(OleInitialize(nullptr));
        // Время жизни OLE привязано к потоку главного окна.
        struct OleScope
        {
            ~OleScope()
            {
                OleUninitialize();
            }
        } oleScope;
        // Состояние просмотрщика должно пережить весь цикл сообщений.
        Browser b;
        b.o = LoadOptions();
        // Число строк возвращено системным разбором командной строки.
        int count;
        // Массив аргументов выделен оболочкой единым блоком и освобождается через LocalFree.
        auto raw = CommandLineToArgvW(GetCommandLineW(), &count);
        // Копии строк можно использовать после освобождения массива оболочки.
        std::vector<std::wstring> args(raw, raw + count);
        LocalFree(raw);
#ifdef ZYL_STORE_BUILD
        if (count >= 2 && (args[1] == L"--integration" || args[1] == L"--register")) return ERROR_NOT_SUPPORTED;
#endif
        if (count >= 2 && (args[1] == L"--integration" || args[1] == L"--register"))
            return RunSetupCommand(b.o, args);
        if (count == 2 && args[1] == L"--settings")
        {
            Settings(nullptr, b.o);
            return 0;
        }
        if (count == 3 && args[1] == L"sfx") {
            const auto zip = fs::absolute(args[2]);
            if (_wcsicmp(zip.extension().c_str(), L".zip") || !fs::is_regular_file(zip)) return ERROR_INVALID_PARAMETER;
            const auto entries = Catalog(b.o, zip, {});
            std::wstring secret;
            if (std::any_of(entries.begin(), entries.end(), [](const Entry &e) { return e.encrypted; }) && !Ask(nullptr, b, secret)) return ERROR_CANCELLED;
            StartSfx(b.o, {zip.wstring()}, true, 0, secret, true);
            return 0;
        }
        if (count == 3 && args[1] == L"browse")
            b.initial = args[2];
        else if (count >= 2)
        {
            StartProgress(nullptr, b.o, count == 3 && args[1] == L"create" ? L"create" : L"extract", args.back());
            return 0;
        }
        RunBrowser(nullptr, b, show);
        if (b.updates.ready) InstallRelease(*b.updates.ready);
        return 0;
    }
    catch (const winrt::hresult_error &e)
    {
        MessageBoxW(nullptr, e.message().c_str(), L"Zyl", MB_ICONERROR);
        return 1;
    }
    catch (const std::exception &ex)
    {
        MessageBoxW(nullptr, Wide(ex.what()).c_str(), L"Zyl", MB_ICONERROR);
        return 1;
    }
}
