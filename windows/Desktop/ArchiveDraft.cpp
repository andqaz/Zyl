// Окно нового архива использует список и панель команд просмотрщика.
// Хранит исходные пути до сохранения и передаёт их общей операции упаковки.
#include "ArchiveDrop.h"
#include "ArchiveTools.h"
#include <shlwapi.h>
#include <list>
#include <winrt/base.h>

namespace {
struct SourceRow {
    std::wstring path, name, parent;
    bool folder;
    uintmax_t size;
};

struct Draft {
    const Options &options;
    std::list<SourceRow> sources;
    int column{};
    bool descending{};
    fs::path published;
    bool saving{};
};

int CALLBACK CompareRows(LPARAM first, LPARAM second, LPARAM context)
{
    const auto &a = *reinterpret_cast<const SourceRow *>(first);
    const auto &b = *reinterpret_cast<const SourceRow *>(second);
    const auto &draft = *reinterpret_cast<const Draft *>(context);
    if (a.folder != b.folder) return a.folder ? -1 : 1;
    int result = 0;
    if (draft.column == 1) result = StrCmpLogicalW(a.parent.c_str(), b.parent.c_str());
    if (draft.column == 2) result = int(a.size > b.size) - int(a.size < b.size);
    if (!result) result = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
    if (!result) result = StrCmpLogicalW(a.path.c_str(), b.path.c_str());
    return draft.descending ? -result : result;
}

void SortRows(HWND list, Draft &draft)
{
    ListView_SortItems(list, CompareRows, reinterpret_cast<LPARAM>(&draft));
    HWND header = ListView_GetHeader(list);
    for (int i = 0; i < Header_GetItemCount(header); ++i) {
        HDITEMW item{};
        item.mask = HDI_FORMAT;
        Header_GetItem(header, i, &item);
        item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == draft.column) item.fmt |= draft.descending ? HDF_SORTDOWN : HDF_SORTUP;
        Header_SetItem(header, i, &item);
    }
}

void UpdateStatus(HWND w, const Draft &draft)
{
    auto count = draft.options.text(L"EntryCount");
    auto token = count.find(L"{0}");
    if (token != count.npos) count.replace(token, 3, std::to_wstring(draft.sources.size()));
    auto selected = draft.options.text(L"SelectionCount") + L": " +
                    std::to_wstring(ListView_GetSelectedCount(GetDlgItem(w, ID_LIST)));
    SendDlgItemMessageW(w, ID_STATUS, SB_SETTEXTW, 0, (LPARAM)count.c_str());
    SendDlgItemMessageW(w, ID_STATUS, SB_SETTEXTW, 1, (LPARAM)selected.c_str());
}

void LayoutDraft(HWND w)
{
    RECT area{};
    GetClientRect(w, &area);
    auto px = [dpi = GetDpiForWindow(w)](int value) { return MulDiv(value, dpi, 96); };
    int x = px(8);
    for (int id : {ID_ADD, ID_DELETE, ID_SAVE, ID_SFX}) {
        MoveWindow(GetDlgItem(w, id), x, px(5), px(84), px(51), TRUE);
        x += px(86);
    }
    MoveWindow(GetDlgItem(w, ID_HINT), px(14), px(60), std::max(1L, area.right - px(28)), px(38), TRUE);
    HWND list = GetDlgItem(w, ID_LIST);
    const int statusTop = area.bottom - px(28);
    MoveWindow(list, 0, px(103), area.right, std::max(1, statusTop - px(103)), TRUE);
    MoveWindow(GetDlgItem(w, ID_STATUS), 0, statusTop, area.right, px(28), TRUE);
    int parts[] = {area.right / 2, -1};
    SendDlgItemMessageW(w, ID_STATUS, SB_SETPARTS, 2, (LPARAM)parts);
    RECT viewport{};
    GetClientRect(list, &viewport);
    int nameWidth = std::max(px(90), int(viewport.right * .32));
    ListView_SetColumnWidth(list, 0, nameWidth);
    ListView_SetColumnWidth(list, 1, std::max(px(90), int(viewport.right) - nameWidth - px(96)));
    ListView_SetColumnWidth(list, 2, px(96));
}

void AddSources(HWND w, Draft &draft, const std::vector<std::wstring> &paths)
{
    HWND list = GetDlgItem(w, ID_LIST);
    for (const auto &path : paths) {
        if (std::any_of(draft.sources.begin(), draft.sources.end(), [&](const auto &other) {
            return !_wcsicmp(path.c_str(), other.path.c_str());
        })) continue;
        fs::path source(path);
        auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) throw std::system_error(GetLastError(), std::system_category());
        Entry entry{source.filename().wstring(), 0, bool(attributes & FILE_ATTRIBUTE_DIRECTORY), false};
        if (entry.name.empty()) entry.name = path;
        wchar_t size[64]{};
        if (!entry.folder) {
            entry.size = fs::file_size(source);
            StrFormatByteSizeW(entry.size, size, ARRAYSIZE(size));
        }
        auto parent = source.parent_path().wstring();
        LVITEMW row{};
        row.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM;
        row.iItem = ListView_GetItemCount(list);
        row.pszText = entry.name.data();
        row.iImage = FileAppearance(entry).icon;
        auto &record = draft.sources.emplace_back(SourceRow{path, entry.name, parent, entry.folder, entry.size});
        row.lParam = reinterpret_cast<LPARAM>(&record);
        int index = ListView_InsertItem(list, &row);
        if (index < 0) { draft.sources.pop_back(); throw std::runtime_error("ListView_InsertItem"); }
        ListView_SetItemText(list, index, 1, parent.data());
        ListView_SetItemText(list, index, 2, size);
        EnableWindow(GetDlgItem(w, ID_SAVE), TRUE);
        EnableWindow(GetDlgItem(w, ID_SFX), TRUE);
    }
    SortRows(list, draft);
    UpdateStatus(w, draft);
}

INT_PTR CALLBACK DraftProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    auto *draft = reinterpret_cast<Draft *>(GetWindowLongPtrW(w, DWLP_USER));
    try {
        if (msg == WM_INITDIALOG) {
            draft = reinterpret_cast<Draft *>(lp);
            SetWindowLongPtrW(w, DWLP_USER, lp);
            const auto &o = draft->options;
            SetPropW(w, L"ZylArchive", (HANDLE)1);
            SetPropW(w, L"ZylToolOptions", (HANDLE)&o);
            SetPropW(w, L"ZylToolLabel", (HANDLE)SendMessageW(w, WM_GETFONT, 0, 0));
            SetWindowTextW(w, (o.text(L"NewArchive") + L" — Zyl").c_str());
            for (auto [id, key] : {std::pair{ID_ADD,L"ToolAdd"}, {ID_DELETE,L"ToolDelete"},
                                   {ID_SAVE,L"ToolSave"}, {ID_HINT,L"DraftHint"}})
                SetDlgItemTextW(w, id, o.text(key).c_str());
            HWND list = GetDlgItem(w, ID_LIST);
            ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
            InitArchiveList(list);
            int i = 0;
            for (auto key : {L"Name", L"Source", L"Size"}) {
                auto label = o.text(key);
                LVCOLUMNW col{};
                col.mask = LVCF_TEXT | LVCF_FMT;
                col.pszText = label.data();
                col.fmt = i == 2 ? LVCFMT_RIGHT : LVCFMT_LEFT;
                ListView_InsertColumn(list, i, &col);
                ++i;
            }
            InitArchiveStatus(GetDlgItem(w, ID_STATUS));
            SortRows(list, *draft);
            UpdateStatus(w, *draft);
            ApplyTheme(w, o);
            const auto bg = IsDark(o) ? RGB(32,33,35) : GetSysColor(COLOR_WINDOW);
            ListView_SetBkColor(list, bg);
            ListView_SetTextBkColor(list, bg);
            ListView_SetTextColor(list, IsDark(o) ? RGB(244,246,247) : GetSysColor(COLOR_WINDOWTEXT));
            EnableWindow(GetDlgItem(w, ID_SAVE), FALSE);
            EnableWindow(GetDlgItem(w, ID_DELETE), FALSE);
            RegisterArchiveDrop(w, [draft](POINTL, bool active, bool){return active && !draft->saving;},
                [w,draft](auto paths){ AddSources(w, *draft, paths); });
            LayoutDraft(w);
            return TRUE;
        }
        if (!draft) return FALSE;
        if (msg == WM_DESTROY) {
            RevokeDragDrop(w);
            DeleteObject(RemovePropW(w, L"ZylToolFont"));
            return TRUE;
        }
        if (msg == WM_SIZE) { LayoutDraft(w); return TRUE; }
        if (msg == WM_GETMINMAXINFO) {
            auto &info = *reinterpret_cast<MINMAXINFO *>(lp);
            info.ptMinTrackSize = {MulDiv(470,GetDpiForWindow(w),96), MulDiv(270,GetDpiForWindow(w),96)};
            return TRUE;
        }
        if (auto painted = Palette(w, msg, wp, lp)) return painted;
        HWND list = GetDlgItem(w, ID_LIST);
        if (msg == WM_NOTIFY) {
            auto &header = *reinterpret_cast<NMHDR *>(lp);
            if (header.hwndFrom == list && header.code == LVN_ITEMCHANGED) {
                UpdateStatus(w, *draft);
                EnableWindow(GetDlgItem(w, ID_DELETE), ListView_GetSelectedCount(list) != 0);
            }
            if (header.hwndFrom == list && header.code == LVN_COLUMNCLICK) {
                int column = reinterpret_cast<NMLISTVIEW *>(lp)->iSubItem;
                draft->descending = column == draft->column && !draft->descending;
                draft->column = column;
                SortRows(list, *draft);
            }
            if (header.hwndFrom == list && header.code == LVN_KEYDOWN &&
                reinterpret_cast<NMLVKEYDOWN *>(lp)->wVKey == VK_DELETE)
                PostMessageW(w, WM_COMMAND, ID_DELETE, 0);
        }
        if (msg != WM_COMMAND && msg != WM_CLOSE) return FALSE;
        if (draft->saving) return TRUE;
        switch (msg == WM_CLOSE ? IDCANCEL : LOWORD(wp)) {
        case ID_ADD:
            AddSources(w, *draft, PickInputs(w, draft->options.text(L"UseSelection").c_str()));
            return TRUE;
        case ID_DELETE:
            for (int i = ListView_GetItemCount(list)-1; i >= 0; --i)
                if (ListView_GetItemState(list,i,LVIS_SELECTED)) {
                    LVITEMW item{};
                    item.mask = LVIF_PARAM;
                    item.iItem = i;
                    if (!ListView_GetItem(list, &item)) continue;
                    ListView_DeleteItem(list,i);
                    draft->sources.remove_if([&](const SourceRow &row) { return (LPARAM)&row == item.lParam; });
                }
            UpdateStatus(w, *draft);
            EnableWindow(GetDlgItem(w, ID_SAVE), !draft->sources.empty());
            EnableWindow(GetDlgItem(w, ID_SFX), !draft->sources.empty());
            return TRUE;
        case ID_SFX: {
            std::vector<std::wstring> paths;
            for (const auto &row : draft->sources) paths.push_back(row.path);
            if (!paths.empty()) StartSfx(draft->options, paths);
            return TRUE;
        }
        case ID_SAVE:
            if (!draft->sources.empty()) {
                std::vector<std::wstring> paths;
                for (const auto &row : draft->sources) paths.push_back(row.path);
                auto op = ConfigureArchive(w, draft->options, paths);
                if (!op) return TRUE;
                InitJob(*op);
                draft->saving = true;
                EnableWindow(w, FALSE);
                ShowProgress(*op);
                EnableWindow(w, TRUE);
                draft->saving = false;
                if (!op->published.empty()) {
                    draft->published = op->published;
                    EndDialog(w, IDOK);
                } else SetActiveWindow(w);
            }
            return TRUE;
        case IDCANCEL:
            if (draft->sources.empty() || MessageBoxW(w, draft->options.text(L"DiscardDraft").c_str(),
                    L"Zyl", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES) EndDialog(w, IDCANCEL);
            return TRUE;
        }
    } catch (const std::exception &e) {
        if (draft && draft->saving) { draft->saving = false; EnableWindow(w, TRUE); }
        MessageBoxW(w, Wide(e.what()).c_str(), L"Zyl", MB_ICONERROR);
    }
    return FALSE;
}
}

fs::path ComposeArchive(HWND owner, const Options &options)
{
    Draft draft{options};
    if (DialogBoxParamW(nullptr, MAKEINTRESOURCEW(ID_DRAFT), owner, DraftProc, (LPARAM)&draft) == -1)
        winrt::throw_last_error();
    return draft.published;
}
