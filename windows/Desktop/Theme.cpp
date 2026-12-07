// Оформление системных контролов. Высококонтрастная тема сохраняет системные цвета и фокус клавиатуры.
#include "../Progress/SystemAccent.h"
#include "../Progress/resource.h"
#include "ArchiveTools.h"
#include "Desktop.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>

bool IsDark(const Options &o)
{
    HIGHCONTRASTW hc{sizeof(hc)};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
    if (hc.dwFlags & HCF_HIGHCONTRASTON)
        return false;
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return o.theme == 2 || (o.theme == 0 && !light);
}

void ApplyTheme(HWND w, const Options &o)
{
    BOOL dark = IsDark(o);
    HIGHCONTRASTW hc{sizeof(hc)};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
    SetPropW(w, L"ZylDark", (HANDLE)(INT_PTR)dark);
    SetPropW(w, L"ZylHC", (HANDLE)(INT_PTR)(hc.dwFlags & HCF_HIGHCONTRASTON));
    auto accent = SystemAccent((hc.dwFlags & HCF_HIGHCONTRASTON) != 0);
    SetPropW(w, L"ZylAccent", (HANDLE)(ULONG_PTR)accent);
    int dpi = GetDpiForWindow(w);
    for (auto [type, metric] : {std::pair{ICON_SMALL, SM_CXSMICON}, {ICON_BIG, SM_CXICON}})
    {
        int side = GetSystemMetricsForDpi(metric, dpi);
        auto icon =
            LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_APPICON), IMAGE_ICON, side, side, LR_SHARED);
        SendMessageW(w, WM_SETICON, type, (LPARAM)icon);
    }
    DwmSetWindowAttribute(w, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    EnumChildWindows(
        w,
        [](HWND child, LPARAM mode) -> BOOL {
            SetWindowTheme(child, mode ? L"DarkMode_Explorer" : L"Explorer", nullptr);
            wchar_t cls[32];
            GetClassNameW(child, cls, 32);
            if (!_wcsicmp(cls, L"ComboBox"))
                ThemeCombo(child);
            return TRUE;
        },
        dark);
    RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

INT_PTR Palette(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_DRAWITEM && ((DRAWITEMSTRUCT *)lp)->CtlType == ODT_COMBOBOX)
        return ComboItem(w, *(DRAWITEMSTRUCT *)lp);
    if (GetPropW(w, L"ZylHC"))
        return FALSE;
    bool dark = GetPropW(w, L"ZylDark") != nullptr;
    COLORREF bg = dark ? RGB(32, 33, 35) : RGB(249, 249, 249);
    COLORREF fg = dark ? RGB(244, 246, 247) : RGB(28, 30, 32), accent = (COLORREF)(ULONG_PTR)GetPropW(w, L"ZylAccent");
    if (msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX)
    {
        auto dc = (HDC)wp;
        auto fill = dark ? RGB(47, 47, 47) : GetSysColor(COLOR_WINDOW);
        SetTextColor(dc, fg);
        SetBkColor(dc, fill);
        SetDCBrushColor(dc, fill);
        return (INT_PTR)GetStockObject(DC_BRUSH);
    }
    if (msg == WM_CTLCOLORDLG || msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN)
    {

        HDC dc = (HDC)wp;
        SetBkColor(dc, bg);
        SetDCBrushColor(dc, bg);
        SetTextColor(dc, fg);
        return (INT_PTR)GetStockObject(DC_BRUSH);
    }
    if (msg == WM_DRAWITEM && wp == ID_BRAND)
    {
        auto d = (DRAWITEMSTRUCT *)lp;
        SetDCBrushColor(d->hDC, bg);
        FillRect(d->hDC, &d->rcItem, (HBRUSH)GetStockObject(DC_BRUSH));
        DrawIconEx(d->hDC, 0, 0,
                   (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(103), IMAGE_ICON, 64, 64, LR_SHARED),
                   64, 64, 0, nullptr, DI_NORMAL);
        return TRUE;
    }
    if (msg != WM_NOTIFY)
        return FALSE;
    auto d = (NMCUSTOMDRAW *)lp;
    if (d->hdr.code != NM_CUSTOMDRAW || d->dwDrawStage != CDDS_PREPAINT)
        return FALSE;
    wchar_t cls[32];
    GetClassNameW(d->hdr.hwndFrom, cls, 32);
    if (_wcsicmp(cls, L"Button"))
        return FALSE;
    int style = GetWindowLongW(d->hdr.hwndFrom, GWL_STYLE) & BS_TYPEMASK;
    if (style != BS_PUSHBUTTON && style != BS_DEFPUSHBUTTON)
        return FALSE;
    if (DrawArchiveTool(w, *d))
    {
        SetWindowLongPtrW(w, DWLP_MSGRESULT, CDRF_SKIPDEFAULT);
        return TRUE;
    }
    bool primary = d->hdr.idFrom == ID_OPEN || d->hdr.idFrom == IDOK, disabled = (d->uItemState & CDIS_DISABLED) != 0;
    auto fill = primary && !disabled ? accent : dark ? RGB(52, 55, 58) : RGB(255, 255, 255);
    if (d->uItemState & CDIS_HOT)
        fill = primary ? accent : (dark ? RGB(62, 65, 68) : RGB(241, 245, 246));
    auto dc = d->hdc;
    SetDCBrushColor(dc, bg);
    FillRect(dc, &d->rc, (HBRUSH)GetStockObject(DC_BRUSH));
    auto brush = SelectObject(dc, GetStockObject(DC_BRUSH)), pen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, primary && !disabled ? fill : dark ? RGB(74, 77, 81) : RGB(210, 215, 218));
    auto r = d->rc;
    RoundRect(dc, r.left, r.top, r.right, r.bottom, 9, 9);
    SelectObject(dc, brush);
    SelectObject(dc, pen);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, disabled ? GetSysColor(COLOR_GRAYTEXT) : primary ? AccentText() : fg);
    if (d->uItemState & CDIS_SELECTED)
        OffsetRect(&r, 0, 1);
    auto text = WindowText(d->hdr.hwndFrom);
    if (!GetPropW(w, L"ZylArchive") && GetDlgItem(w, ID_WELCOME))
    {
        const int id = (int)d->hdr.idFrom;
        const bool horizontal = id == ID_ABOUT || id == ID_PREF;
        wchar_t glyph = horizontal ? (id == ID_PREF ? 0xe713 : 0xe946) : (id == ID_OPEN ? 0xe838 : 0xe710);
        int dpi = GetDpiForWindow(w);
        auto px = [&](int v) { return MulDiv(v, dpi, 96); };
        RECT icon = r;
        SIZE label{};
        GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &label);
        if (horizontal)
        {
            icon.left += std::max(0L, (r.right - r.left - label.cx - px(26)) / 2);
            icon.right = icon.left + px(20);
            r.left = icon.right + px(6);
        }
        else
        {
            icon.top += px(6);
            icon.bottom = icon.top + px(28);
            r.top = icon.bottom;
            r.bottom -= px(4);
        }
        auto font = CreateFontW(-px(horizontal ? 16 : 23), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                CLEARTYPE_QUALITY, 0, L"Segoe Fluent Icons");
        auto old = SelectObject(dc, font);
        DrawTextW(dc, &glyph, 1, &icon, DT_VCENTER | DT_CENTER | DT_SINGLELINE);
        SelectObject(dc, old);
        DeleteObject(font);
        DrawTextW(dc, text.c_str(), -1, &r, DT_VCENTER | DT_SINGLELINE | (horizontal ? DT_LEFT : DT_CENTER));
    }
    else
        DrawTextW(dc, text.c_str(), -1, &r, DT_VCENTER | DT_SINGLELINE | DT_CENTER);
    if ((d->uItemState & CDIS_FOCUS) && !(SendMessageW(w, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
    {
        InflateRect(&r, -4, -4);
        DrawFocusRect(dc, &r);
    }
    SetWindowLongPtrW(w, DWLP_MSGRESULT, CDRF_SKIPDEFAULT);
    return TRUE;
}
