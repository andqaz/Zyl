// Заголовки таблицы, выделение строк и кэш системных значков по расширению файла.
#include "ArchiveTools.h"
#include <map>
#include <shellapi.h>
#include <shlwapi.h>

const FileVisual &FileAppearance(const Entry &e)
{
    static std::map<std::wstring, FileVisual> types;
    auto key = e.folder ? L"/" : fs::path(e.name).extension().wstring();
    CharLowerBuffW(key.data(), (DWORD)key.size());
    auto [it, fresh] = types.try_emplace(key);
    if (fresh)
    {
        SHFILEINFOW s{};
        std::wstring sample = e.folder ? L"folder" : L"file" + key;
        SHGetFileInfoW(sample.c_str(), e.folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &s, sizeof(s),
                       SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_TYPENAME);
        it->second = {s.iIcon, s.szTypeName};
    }
    return it->second;
}

static LRESULT CALLBACK Header(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR)
{
    HWND w = GetParent(GetParent(h));
    if ((msg == WM_PAINT || msg == WM_PRINTCLIENT) && !GetPropW(w, L"ZylHC"))
    {
        PAINTSTRUCT ps{};
        HDC dc = msg == WM_PAINT ? BeginPaint(h, &ps) : (HDC)wp;
        int saved = SaveDC(dc);
        bool dark = GetPropW(w, L"ZylDark");
        RECT bounds;
        GetClientRect(h, &bounds);
        auto brush = (HBRUSH)GetStockObject(DC_BRUSH);
        SetDCBrushColor(dc, dark ? RGB(44, 45, 47) : RGB(240, 241, 243));
        FillRect(dc, &bounds, brush);
        SetTextColor(dc, dark ? RGB(218, 219, 221) : RGB(68, 70, 74));
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0));
        int gap = MulDiv(9, GetDpiForWindow(h), 96);
        for (int i = 0; i < Header_GetItemCount(h); ++i)
        {
            RECT r;
            Header_GetItemRect(h, i, &r);
            wchar_t label[128]{};
            HDITEMW item{};
            item.mask = HDI_TEXT | HDI_FORMAT;
            item.pszText = label;
            item.cchTextMax = 128;
            Header_GetItem(h, i, &item);
            r.left += gap;
            r.right -= gap;
            if (item.fmt & (HDF_SORTUP | HDF_SORTDOWN))
            {
                int x = i == 2 ? r.left + gap : r.right - gap, y = (r.top + r.bottom) / 2;
                int dy = (item.fmt & HDF_SORTUP) ? -2 : 2;
                auto old = SelectObject(dc, GetStockObject(DC_PEN));
                SetDCPenColor(dc, GetTextColor(dc));
                MoveToEx(dc, x - 3, y - dy, nullptr);
                LineTo(dc, x, y + dy);
                LineTo(dc, x + 3, y - dy);
                SelectObject(dc, old);
                if (i == 2)
                    r.left += 2 * gap;
                else
                    r.right -= 2 * gap;
            }
            DrawTextW(dc, label, -1, &r, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | (i == 2 ? DT_RIGHT : DT_LEFT));
        }
        auto line = bounds;
        line.top = line.bottom - 1;
        SetDCBrushColor(dc, dark ? RGB(66, 67, 69) : RGB(218, 219, 221));
        FillRect(dc, &line, brush);
        RestoreDC(dc, saved);
        if (msg == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(h, Header, id);
    return DefSubclassProc(h, msg, wp, lp);
}

void InitArchiveList(HWND list)
{
    SHFILEINFOW s{};
    auto images = (HIMAGELIST)SHGetFileInfoW(L"file.txt", FILE_ATTRIBUTE_NORMAL, &s, sizeof(s),
                                             SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES);
    ListView_SetImageList(list, images, LVSIL_SMALL);
    SetWindowSubclass(ListView_GetHeader(list), Header, 1, 0);
}

bool DrawArchiveSelection(HWND w, NMLVCUSTOMDRAW &d, const Entry &e, const Options &o, size_t folderLength)
{
    auto list = d.nmcd.hdr.hwndFrom;
    int index = (int)d.nmcd.dwItemSpec;
    if (GetPropW(w, L"ZylHC") || !(ListView_GetItemState(list, index, LVIS_SELECTED) & LVIS_SELECTED))
        return false;
    HDC dc = d.nmcd.hdc;
    int saved = SaveDC(dc);
    RECT row;
    ListView_GetItemRect(list, index, &row, LVIR_BOUNDS);
    auto accent = (COLORREF)(ULONG_PTR)GetPropW(w, L"ZylAccent");
    SetDCBrushColor(dc, accent);
    FillRect(dc, &row, (HBRUSH)GetStockObject(DC_BRUSH));
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);
    int gap = MulDiv(8, GetDpiForWindow(list), 96);
    auto &visual = FileAppearance(e);
    RECT icon;
    ListView_GetItemRect(list, index, &icon, LVIR_ICON);
    auto images = ListView_GetImageList(list, LVSIL_SMALL);
    int width, height;
    ImageList_GetIconSize(images, &width, &height);
    ImageList_Draw(images, visual.icon, dc, icon.left, (row.top + row.bottom - height) / 2, ILD_TRANSPARENT);
    wchar_t size[64]{};
    if (!e.folder)
        StrFormatByteSizeW(e.size, size, 64);
    std::wstring values[] = {e.folder ? e.name : e.name.substr(folderLength),
                             e.folder ? o.text(L"Folder") : visual.type, size};
    for (int i = 0; i < 3; ++i)
    {
        RECT r;
        ListView_GetSubItemRect(list, index, i, LVIR_LABEL, &r);
        r.left += i ? gap : 2;
        r.right -= gap;
        DrawTextW(dc, values[i].c_str(), -1, &r,
                  DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX | (i == 2 ? DT_RIGHT : DT_LEFT));
    }
    RestoreDC(dc, saved);
    return true;
}
