// Компактная панель команд на нативных кнопках с подписями, состояниями фокуса и иконками Windows.
#include "ArchiveTools.h"
#include "PopupTheme.h"
static constexpr struct
{
    int id;
    wchar_t glyph;
} commands[] = {{ID_OPEN, 0xe838}, {ID_PACK, 0xe710}, {ID_ADD, 0xe8b7},  {ID_DELETE, 0xe74d},     {ID_EXTRACT, 0xe896},
                {ID_TEST, 0xe73e}, {ID_FILE, 0xe890}, {ID_SAVE, 0xe74e}, {ID_PROPERTIES, 0xe946}, {ID_PREF, 0xe713}};

wchar_t ArchiveGlyph(UINT id)
{
    if (id == ID_EXTRACT_SELECTED) id = ID_EXTRACT;
    if (id == ID_MORE) return 0xe712;
    if (id == ID_SELECT_ALL) return 0xe8b3;
    for (auto cmd : commands)
        if (cmd.id == id) return cmd.glyph;
    return 0;
}

void LayoutArchive(HWND w)
{
    RECT r;
    GetClientRect(w, &r);
    int dpi = GetDpiForWindow(w);
    auto px = [&](int n) { return MulDiv(n, dpi, 96); };
    auto move = [&](int id, int x, int y, int width, int height) {
        MoveWindow(GetDlgItem(w, id), x, y, width, height, TRUE);
    };
    int margin = px(14), width = r.right - 2 * margin;
    constexpr int count = sizeof(commands) / sizeof(commands[0]);
    auto options = static_cast<Options *>(GetPropW(w, L"ZylToolOptions"));
    if (!options)
        return;
    // Подписи измеряются шрифтом окна, чтобы все три языка помещались и при увеличенном DPI.
    int sizes[count]{}, total = 0;
    HDC dc = GetDC(w);
    auto old = SelectObject(dc, (HFONT)SendMessageW(w, WM_GETFONT, 0, 0));
    for (int i = 0; i < count; ++i)
    {
        auto id = commands[i].id;
        auto label = id == ID_ADD      ? options->text(L"ToolAdd")
                     : id == ID_DELETE ? options->text(L"ToolDelete")
                                       : WindowText(GetDlgItem(w, id));
        SIZE extent{};
        GetTextExtentPoint32W(dc, label.c_str(), (int)label.size(), &extent);
        sizes[i] = std::max(px(60), int(extent.cx) + px(16));
        total += sizes[i];
    }
    SelectObject(dc, old);
    ReleaseDC(w, dc);
    const int moreWidth = px(60);
    int shown = count;
    if (total > width)
        while (shown && total + moreWidth > width)
            total -= sizes[--shown];
    int x = margin;
    for (int i = 0; i < count; ++i)
    {
        ShowWindow(GetDlgItem(w, commands[i].id), i < shown ? SW_SHOWNA : SW_HIDE);
        if (i < shown)
        {
            move(commands[i].id, x, px(5), sizes[i], px(53));
            x += sizes[i];
        }
    }
    SetDlgItemTextW(w, ID_MORE, options->text(L"MoreTools").c_str());
    ShowWindow(GetDlgItem(w, ID_MORE), shown < count ? SW_SHOWNA : SW_HIDE);
    move(ID_MORE, x, px(5), moreWidth, px(53));
    move(ID_UP, margin, px(65), px(31), px(27));
    move(ID_PATH, margin + px(40), px(69), width - px(255), px(22));
    move(ID_SEARCH, r.right - margin - px(205), px(65), px(205), px(27));
    int statusTop = r.bottom - px(28);
    move(ID_LIST, 0, px(100), r.right, std::max(0, statusTop - px(100)));
    move(ID_STATUS, 0, statusTop, r.right, px(28));
    int parts[] = {r.right / 3, 2 * r.right / 3, -1};
    SendDlgItemMessageW(w, ID_STATUS, SB_SETPARTS, 3, (LPARAM)parts);
    auto list = GetDlgItem(w, ID_LIST);
    RECT content{};
    GetClientRect(list, &content);
    ListView_SetColumnWidth(list, 0, std::max(1L, content.right - px(270)));
    ListView_SetColumnWidth(list, 1, px(172));
    ListView_SetColumnWidth(list, 2, px(98));
}

void ShowMoreTools(HWND w)
{
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return;
    for (auto command : commands)
    {
        HWND button = GetDlgItem(w, command.id);
        if (!IsWindowVisible(button))
            AppendMenuW(menu, MF_STRING | (IsWindowEnabled(button) ? MF_ENABLED : MF_GRAYED), command.id,
                        WindowText(button).c_str());
    }
    RECT rect{};
    GetWindowRect(GetDlgItem(w, ID_MORE), &rect);
    auto selected = TrackArchivePopup(w, menu, {rect.left, rect.bottom});
    DestroyMenu(menu);
    if (selected)
        PostMessageW(w, WM_COMMAND, selected, 0);
}

bool DrawArchiveTool(HWND w, NMCUSTOMDRAW &d)
{
    if (!GetPropW(w, L"ZylArchive") || GetPropW(w, L"ZylHC") || d.dwDrawStage != CDDS_PREPAINT)
        return false;
    wchar_t glyph = ArchiveGlyph((UINT)d.hdr.idFrom);
    if (!glyph)
        return false;
    bool dark = GetPropW(w, L"ZylDark"), hot = d.uItemState & CDIS_HOT, down = d.uItemState & CDIS_SELECTED,
         disabled = !IsWindowEnabled(d.hdr.hwndFrom);
    HDC dc = d.hdc;
    int saved = SaveDC(dc);
    int dpi = GetDpiForWindow(w);
    auto px = [&](int n) { return MulDiv(n, dpi, 96); };
    COLORREF bg = dark ? RGB(32, 33, 35) : RGB(249, 249, 249), fg = dark ? RGB(245, 245, 245) : RGB(33, 33, 33);
    RECT r = d.rc;
    SetDCBrushColor(dc, bg);
    auto brush = GetStockObject(DC_BRUSH);
    FillRect(dc, &r, (HBRUSH)brush);
    SelectObject(dc, brush);
    SelectObject(dc, GetStockObject(NULL_PEN));
    if ((hot || down) && !disabled)
    {
        SetDCBrushColor(dc, dark ? RGB(57, 58, 60) : RGB(231, 232, 234));
        RoundRect(dc, r.left, r.top, r.right, r.bottom, px(8), px(8));
    }
    SetBkMode(dc, TRANSPARENT);
    auto font = (HFONT)GetPropW(w, L"ZylToolFont");
    if (!font)
    {
        font = CreateFontW(-px(21), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                           L"Segoe Fluent Icons");
        SetPropW(w, L"ZylToolFont", font);
    }
    auto old = SelectObject(dc, font);
    SetTextColor(dc, disabled ? GetSysColor(COLOR_GRAYTEXT) : fg);
    RECT icon = r;
    icon.top += px(3);
    icon.bottom = icon.top + px(28);
    DrawTextW(dc, &glyph, 1, &icon, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, old);
    RECT label = r;
    label.top += px(31);
    label.bottom -= px(3);
    auto text = WindowText(d.hdr.hwndFrom);
    if (d.hdr.idFrom == ID_ADD || d.hdr.idFrom == ID_DELETE)
    {
        if (auto o = (Options *)GetPropW(w, L"ZylToolOptions"))
            text = o->text(d.hdr.idFrom == ID_ADD ? L"ToolAdd" : L"ToolDelete");
    }
    DrawTextW(dc, text.c_str(), -1, &label, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if ((d.uItemState & CDIS_FOCUS) && !(SendMessageW(w, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
    {
        InflateRect(&r, -2, -2);
        DrawFocusRect(dc, &r);
    }
    RestoreDC(dc, saved);
    return true;
}
