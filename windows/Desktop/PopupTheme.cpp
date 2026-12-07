// Оформляет нативное меню Win32. Оболочка управляет навигацией и закрытием,
// а подписи для экранных дикторов сохраняются через MSAAMENUINFO.
#include "PopupTheme.h"
#include "ArchiveTools.h"
#include <oleacc.h>
#include <vector>

namespace
{
struct MenuRow
{
    MSAAMENUINFO accessible{};
    std::wstring label;
    wchar_t icon{};
    bool separator{};
    HFONT iconFont{};
};
} // namespace

UINT TrackArchivePopup(HWND owner, HMENU menu, POINT position)
{
    auto show = [&] {
        return TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, position.x, position.y, owner, nullptr);
    };
    if (GetPropW(owner, L"ZylHC"))
        return show();
    const int count = GetMenuItemCount(menu);
    if (count <= 0)
        return 0;
    const bool dark = GetPropW(owner, L"ZylDark") != nullptr;
    HBRUSH background = CreateSolidBrush(dark ? RGB(32, 33, 35) : RGB(249, 249, 249));
    MENUINFO style{sizeof(style)};
    style.fMask = MIM_BACKGROUND;
    style.hbrBack = background;
    SetMenuInfo(menu, &style);

    std::vector<MenuRow> rows(count);
    HFONT icons = CreateFontW(-MulDiv(16, GetDpiForWindow(owner), 96), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0,
                              0, CLEARTYPE_QUALITY, 0, L"Segoe Fluent Icons");
    for (int i = 0; i < count; ++i)
    {
        auto &row = rows[i];
        MENUITEMINFOW item{sizeof(item)};
        item.fMask = MIIM_FTYPE | MIIM_ID | MIIM_STRING;
        if (!GetMenuItemInfoW(menu, i, TRUE, &item))
            continue;
        row.label.resize(item.cch + 1);
        item.dwTypeData = row.label.data();
        ++item.cch;
        if (!GetMenuItemInfoW(menu, i, TRUE, &item))
            continue;
        row.label.resize(item.cch);
        row.accessible = {MSAA_MENU_SIG, item.cch, row.label.data()};
        row.separator = (item.fType & MFT_SEPARATOR) != 0;
        row.icon = ArchiveGlyph(item.wID);
        row.iconFont = icons;
        item.fMask = MIIM_FTYPE | MIIM_DATA;
        item.fType |= MFT_OWNERDRAW;
        item.dwItemData = reinterpret_cast<ULONG_PTR>(&row);
        SetMenuItemInfoW(menu, i, TRUE, &item);
    }
    UINT result = show();
    // После закрытия HMENU ещё принадлежит вызывающей стороне.
    for (int i = 0; i < count; ++i)
    {
        MENUITEMINFOW item{sizeof(item)};
        item.fMask = MIIM_DATA | MIIM_FTYPE;
        item.fType = rows[i].separator ? MFT_SEPARATOR : MFT_STRING;
        SetMenuItemInfoW(menu, i, TRUE, &item);
    }
    style.hbrBack = nullptr;
    SetMenuInfo(menu, &style);
    DeleteObject(background);
    DeleteObject(icons);
    return result;
}

bool PaintArchivePopup(HWND owner, UINT message, LPARAM data)
{
    if (message != WM_MEASUREITEM && message != WM_DRAWITEM)
        return false;
    auto px = [&](int value) { return MulDiv(value, GetDpiForWindow(owner), 96); };
    HFONT font = (HFONT)SendMessageW(owner, WM_GETFONT, 0, 0);
    if (message == WM_MEASUREITEM)
    {
        auto &m = *reinterpret_cast<MEASUREITEMSTRUCT *>(data);
        if (m.CtlType != ODT_MENU || !m.itemData)
            return false;
        auto &row = *reinterpret_cast<MenuRow *>(m.itemData);
        HDC dc = GetDC(owner);
        auto old = SelectObject(dc, font);
        SIZE size{};
        GetTextExtentPoint32W(dc, row.label.c_str(), (int)row.label.size(), &size);
        SelectObject(dc, old);
        ReleaseDC(owner, dc);
        m.itemWidth = px(50) + size.cx;
        m.itemHeight = row.separator ? px(9) : std::max(px(32), int(size.cy) + px(10));
        return true;
    }
    auto &d = *reinterpret_cast<DRAWITEMSTRUCT *>(data);
    if (d.CtlType != ODT_MENU || !d.itemData)
        return false;
    auto &row = *reinterpret_cast<MenuRow *>(d.itemData);
    bool dark = GetPropW(owner, L"ZylDark") != nullptr;
    bool disabled = d.itemState & (ODS_DISABLED | ODS_GRAYED);
    bool selected = !disabled && (d.itemState & ODS_SELECTED);
    HDC dc = d.hDC;
    int saved = SaveDC(dc);
    auto brush = (HBRUSH)GetStockObject(DC_BRUSH);
    RECT r = d.rcItem;
    SetDCBrushColor(dc, dark ? RGB(32, 33, 35) : RGB(249, 249, 249));
    FillRect(dc, &r, brush);
    if (row.separator)
    {
        r.left += px(8);
        r.right -= px(8);
        r.top = (r.top + r.bottom) / 2;
        r.bottom = r.top + 1;
        SetDCBrushColor(dc, dark ? RGB(64, 65, 67) : RGB(216, 218, 220));
        FillRect(dc, &r, brush);
    }
    else
    {
        if (selected)
        {
            InflateRect(&r, -px(3), -px(1));
            SelectObject(dc, brush);
            SelectObject(dc, GetStockObject(NULL_PEN));
            SetDCBrushColor(dc, (COLORREF)(ULONG_PTR)GetPropW(owner, L"ZylAccent"));
            RoundRect(dc, r.left, r.top, r.right, r.bottom, px(7), px(7));
        }
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, selected   ? RGB(255, 255, 255)
                         : disabled ? (dark ? RGB(151, 151, 151) : RGB(108, 108, 108))
                         : dark     ? RGB(245, 245, 245)
                                    : RGB(32, 32, 32));
        RECT icon = d.rcItem;
        icon.left += px(9);
        icon.right = icon.left + px(21);
        SelectObject(dc, row.iconFont);
        DrawTextW(dc, &row.icon, 1, &icon, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        RECT text = d.rcItem;
        text.left += px(39);
        text.right -= px(9);
        SelectObject(dc, font);
        DrawTextW(dc, row.label.c_str(), -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    RestoreDC(dc, saved);
    return true;
}
