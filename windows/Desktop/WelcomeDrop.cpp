// Слой перетаскивания живёт только на стартовой странице. Координаты обеих половин
// вычисляются по клиентской ширине, чтобы DPI и размер окна не меняли смысл сброса.
#include "../../shared/formats.h"
#include "WelcomeDrop.h"

DropZone HitDropZone(int x, int width, bool archives)
{
    return archives && x < width / 2 ? DropZone::Extract : DropZone::Pack;
}

DropZone UpdateDropZones(HWND owner, POINTL screen, bool active, bool archives, DropZone previous)
{
    HWND layer = GetDlgItem(owner, ID_DROP_ZONES);
    if (!active)
    {
        if (layer && previous != DropZone::Hidden)
        {
            ShowWindow(layer, SW_HIDE);
            for (int id : {ID_WELCOME, ID_HINT, ID_BRAND, ID_OPEN, ID_PACK, ID_PREF, ID_HELP, ID_ABOUT})
                ShowWindow(GetDlgItem(owner, id), SW_SHOWNA);
        }
        return DropZone::Hidden;
    }
    if (!layer)
        layer = CreateWindowExW(0, L"STATIC", nullptr, WS_CHILD | SS_OWNERDRAW, 0, 0, 0, 0, owner,
                                (HMENU)(INT_PTR)ID_DROP_ZONES, GetModuleHandleW(nullptr), nullptr);
    RECT bounds{};
    GetClientRect(owner, &bounds);
    POINT cursor{screen.x, screen.y};
    ScreenToClient(owner, &cursor);
    const auto zone = HitDropZone(cursor.x, bounds.right, archives);
    if (layer && previous == DropZone::Hidden)
    {
        for (int id : {ID_WELCOME, ID_HINT, ID_BRAND, ID_OPEN, ID_PACK, ID_PREF, ID_HELP, ID_ABOUT})
            ShowWindow(GetDlgItem(owner, id), SW_HIDE);
        SetWindowPos(layer, HWND_TOP, 0, 0, bounds.right, bounds.bottom, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    }
    if (layer && zone != previous)
        InvalidateRect(layer, nullptr, FALSE);
    return zone;
}

void PaintDropZones(HWND owner, const DRAWITEMSTRUCT &item, const Options &options, DropZone zone, bool archives)
{
    const bool contrast = GetPropW(owner, L"ZylHC") != nullptr;
    const bool dark = IsDark(options);
    const COLORREF bg = contrast ? GetSysColor(COLOR_WINDOW) : dark ? RGB(32,33,35) : RGB(249,249,249);
    const COLORREF fg = contrast ? GetSysColor(COLOR_WINDOWTEXT) : dark ? RGB(245,245,245) : RGB(33,33,33);
    const COLORREF accent = contrast ? GetSysColor(COLOR_HIGHLIGHT) : (COLORREF)(ULONG_PTR)GetPropW(owner,L"ZylAccent");
    HDC dc = item.hDC;
    const int saved = SaveDC(dc);
    SetDCBrushColor(dc, bg);
    FillRect(dc, &item.rcItem, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    SelectObject(dc, (HFONT)SendMessageW(owner, WM_GETFONT, 0, 0));
    const auto pixels = [dpi = GetDpiForWindow(owner)](int value) { return MulDiv(value, dpi, 96); };
    const int inset = pixels(12);
    // Оба шрифта выбираются только на время перерисовки; RestoreDC снимет их с контекста.
    const auto symbolFont = CreateFontW(-pixels(36), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe Fluent Icons");
    const auto labelFont = CreateFontW(-pixels(19), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    for (const auto action : {DropZone::Extract, DropZone::Pack})
    {
        const bool pack = action == DropZone::Pack;
        if (!archives && !pack)
            continue;
        RECT box = item.rcItem;
        if (archives)
        {
            if (pack) box.left = box.right / 2;
            else box.right /= 2;
        }
        InflateRect(&box, -inset, -inset);
        const bool selected = zone == action;
        const auto border = CreatePen(PS_DASH, 1, selected ? accent : GetSysColor(COLOR_GRAYTEXT));
        const auto old = SelectObject(dc, border);
        Rectangle(dc, box.left, box.top, box.right, box.bottom);
        SelectObject(dc, old);
        DeleteObject(border);
        SetTextColor(dc, selected ? accent : fg);
        const int center = (box.top + box.bottom) / 2;
        RECT glyphBox{box.left, center - pixels(43), box.right, center + pixels(1)};
        SelectObject(dc, symbolFont);
        DrawTextW(dc, pack ? L"\uE710" : L"\uE896", 1, &glyphBox, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, labelFont);
        SetTextColor(dc, fg);
        box.top = center + pixels(8);
        const auto label = options.text(pack ? L"DropPack" : L"DropExtract");
        DrawTextW(dc, label.c_str(), -1, &box, DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    }
    RestoreDC(dc, saved);
    DeleteObject(symbolFont);
    DeleteObject(labelFont);
}

fs::path DropArchiveName(const std::vector<std::wstring> &paths, const Options &options)
{
    const fs::path first(paths.at(0));
    fs::path parent = first.parent_path();
    // У виртуальной подборки Проводника источники могут находиться в разных каталогах.
    for (const fs::path path : paths)
    {
        if (_wcsicmp(first.root_path().c_str(), path.root_path().c_str()))
            continue;
        while (parent != parent.root_path())
        {
            const auto relative = path.parent_path().lexically_relative(parent);
            if (!relative.empty() && *relative.begin() != L"..") break;
            parent = parent.parent_path();
        }
    }
    auto name = paths.size() == 1 && fs::is_directory(first) ? first.filename() : parent.filename();
    if (name.empty()) name = L"Archive";
    return parent / (name.wstring() + (L"." + std::wstring(zylDefaultFormat(options.format)->ext)));
}
