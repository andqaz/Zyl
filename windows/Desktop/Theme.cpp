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
    // Режим высокой контрастности имеет приоритет над обычной темой.
    HIGHCONTRASTW hc{sizeof(hc)};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
    if (hc.dwFlags & HCF_HIGHCONTRASTON)
        return false;
    // Значение системного параметра темы и длина его представления DWORD.
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return o.theme == 2 || (o.theme == 0 && !light);
}

void ApplyTheme(HWND w, const Options &o)
{
    // Признак выбирает палитру для конкретного окна.
    BOOL dark = IsDark(o);
    // Режим высокой контрастности имеет приоритет над обычной темой.
    HIGHCONTRASTW hc{sizeof(hc)};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
    SetPropW(w, L"ZylDark", (HANDLE)(INT_PTR)dark);
    SetPropW(w, L"ZylHC", (HANDLE)(INT_PTR)(hc.dwFlags & HCF_HIGHCONTRASTON));
    // Источник акцента учитывает режим доступности Windows.
    auto accent = SystemAccent((hc.dwFlags & HCF_HIGHCONTRASTON) != 0);
    SetPropW(w, L"ZylAccent", (HANDLE)(ULONG_PTR)accent);
    // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
    int dpi = GetDpiForWindow(w);
    for (auto [type, metric] : {std::pair{ICON_SMALL, SM_CXSMICON}, {ICON_BIG, SM_CXICON}})
    {
        // Размер системного элемента рассчитывается для масштаба окна.
        int side = GetSystemMetricsForDpi(metric, dpi);
        // Область или ресурс значка выбирается при оформлении текущего элемента.
        auto icon =
            LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_APPICON), IMAGE_ICON, side, side, LR_SHARED);
        SendMessageW(w, WM_SETICON, type, (LPARAM)icon);
    }
    DwmSetWindowAttribute(w, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    EnumChildWindows(
        w,
        [](HWND child, LPARAM mode) -> BOOL {
            SetWindowTheme(child, mode ? L"DarkMode_Explorer" : L"Explorer", nullptr);
            // Имя класса отличает стандартные контролы с разными правилами рисования.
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
    if (msg == WM_NOTIFY && !GetPropW(w, L"ZylArchive") && GetDlgItem(w, ID_WELCOME))
    {
        const auto &header = *reinterpret_cast<NMHDR *>(lp);
        if (header.code == NM_CUSTOMDRAW && (header.idFrom == ID_PREF || header.idFrom == ID_HELP || header.idFrom == ID_ABOUT))
        {
            const auto &draw = *reinterpret_cast<NMCUSTOMDRAW *>(lp);
            if (draw.dwDrawStage == CDDS_PREPAINT)
            {
                const bool contrast = GetPropW(w, L"ZylHC") != nullptr;
                const bool dark = GetPropW(w, L"ZylDark") != nullptr;
                const int saved = SaveDC(draw.hdc);
                SetDCBrushColor(draw.hdc, contrast ? GetSysColor(COLOR_3DFACE) : dark ? RGB(32,33,35) : RGB(249,249,249));
                FillRect(draw.hdc, &draw.rc, (HBRUSH)GetStockObject(DC_BRUSH));
                SetBkMode(draw.hdc, TRANSPARENT);
                SetTextColor(draw.hdc, (draw.uItemState & (CDIS_HOT | CDIS_SELECTED)) ?
                    (contrast ? GetSysColor(COLOR_HIGHLIGHT) : (COLORREF)(ULONG_PTR)GetPropW(w, L"ZylAccent")) :
                    contrast ? GetSysColor(COLOR_BTNTEXT) : dark ? RGB(244,246,247) : RGB(28,30,32));
                auto font = CreateFontW(-MulDiv(19, GetDpiForWindow(w), 96), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                    DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe Fluent Icons");
                SelectObject(draw.hdc, font);
                RECT box = draw.rc;
                if (draw.uItemState & CDIS_SELECTED) OffsetRect(&box, 0, 1);
                wchar_t glyph = ArchiveGlyph((UINT)header.idFrom);
                DrawTextW(draw.hdc, &glyph, 1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                if ((draw.uItemState & CDIS_FOCUS) && !(SendMessageW(w, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
                    DrawFocusRect(draw.hdc, &box);
                RestoreDC(draw.hdc, saved);
                DeleteObject(font);
                SetWindowLongPtrW(w, DWLP_MSGRESULT, CDRF_SKIPDEFAULT);
                return TRUE;
            }
        }
    }
    if (GetPropW(w, L"ZylHC"))
        return FALSE;
    // Признак выбирает палитру для конкретного окна.
    bool dark = GetPropW(w, L"ZylDark") != nullptr;
    // Цвет Win32 хранится в формате COLORREF, который ожидают функции GDI.
    COLORREF bg = dark ? RGB(32, 33, 35) : RGB(249, 249, 249);
    // Цвет Win32 хранится в формате COLORREF, который ожидают функции GDI.
    COLORREF fg = dark ? RGB(244, 246, 247) : RGB(28, 30, 32), accent = (COLORREF)(ULONG_PTR)GetPropW(w, L"ZylAccent");
    if (msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX)
    {
        // Контекст принадлежит Windows на время сообщения рисования.
        auto dc = (HDC)wp;
        // Цвет заливки выбирается по теме и состоянию элемента.
        auto fill = dark ? RGB(47, 47, 47) : GetSysColor(COLOR_WINDOW);
        SetTextColor(dc, fg);
        SetBkColor(dc, fill);
        SetDCBrushColor(dc, fill);
        return (INT_PTR)GetStockObject(DC_BRUSH);
    }
    if (msg == WM_CTLCOLORDLG || msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN)
    {

        // Контекст принадлежит Windows на время сообщения рисования.
        HDC dc = (HDC)wp;
        SetBkColor(dc, bg);
        SetDCBrushColor(dc, bg);
        SetTextColor(dc, fg);
        return (INT_PTR)GetStockObject(DC_BRUSH);
    }
    if (msg == WM_DRAWITEM && wp == ID_BRAND)
    {
        // Параметры отрисовки действительны только во время обработки уведомления.
        auto d = (DRAWITEMSTRUCT *)lp;
        SetDCBrushColor(d->hDC, bg);
        FillRect(d->hDC, &d->rcItem, (HBRUSH)GetStockObject(DC_BRUSH));
        // Размер уже пересчитан компоновкой для текущего DPI. Выбираем соответствующий кадр ICO.
        const int side = d->rcItem.bottom - d->rcItem.top;
        const auto icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_APPICON),
                                            IMAGE_ICON, side, side, LR_SHARED);
        DrawIconEx(d->hDC, 0, 0, icon, side, side, 0, nullptr, DI_NORMAL);
        return TRUE;
    }
    if (msg != WM_NOTIFY)
        return FALSE;
    // Параметры отрисовки действительны только во время обработки уведомления.
    auto d = (NMCUSTOMDRAW *)lp;
    if (d->hdr.code != NM_CUSTOMDRAW || d->dwDrawStage != CDDS_PREPAINT)
        return FALSE;
    // Имя класса отличает стандартные контролы с разными правилами рисования.
    wchar_t cls[32];
    GetClassNameW(d->hdr.hwndFrom, cls, 32);
    if (_wcsicmp(cls, L"Button"))
        return FALSE;
    // Маска типа кнопки отделяет обычные действия от флажков.
    int style = GetWindowLongW(d->hdr.hwndFrom, GWL_STYLE) & BS_TYPEMASK;
    if (style != BS_PUSHBUTTON && style != BS_DEFPUSHBUTTON)
        return FALSE;
    if (DrawArchiveTool(w, *d))
    {
        SetWindowLongPtrW(w, DWLP_MSGRESULT, CDRF_SKIPDEFAULT);
        return TRUE;
    }
    // Главное действие получает акцент только при доступной кнопке.
    bool primary = d->hdr.idFrom == ID_OPEN || d->hdr.idFrom == IDOK, disabled = (d->uItemState & CDIS_DISABLED) != 0;
    // Цвет заливки выбирается по теме и состоянию элемента.
    auto fill = primary && !disabled ? accent : dark ? RGB(52, 55, 58) : RGB(255, 255, 255);
    if (d->uItemState & CDIS_HOT)
        fill = primary ? accent : (dark ? RGB(62, 65, 68) : RGB(241, 245, 246));
    // Контекст принадлежит Windows на время сообщения рисования.
    auto dc = d->hdc;
    SetDCBrushColor(dc, bg);
    FillRect(dc, &d->rc, (HBRUSH)GetStockObject(DC_BRUSH));
    // Общий объект GDI принадлежит системе. Удалять его при выходе из обработчика нельзя.
    auto brush = SelectObject(dc, GetStockObject(DC_BRUSH)), pen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, primary && !disabled ? fill : dark ? RGB(74, 77, 81) : RGB(210, 215, 218));
    // Границы контрола задаются родительским уведомлением.
    auto r = d->rc;
    RoundRect(dc, r.left, r.top, r.right, r.bottom, 9, 9);
    SelectObject(dc, brush);
    SelectObject(dc, pen);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, disabled ? GetSysColor(COLOR_GRAYTEXT) : primary ? AccentText() : fg);
    if (d->uItemState & CDIS_SELECTED)
        OffsetRect(&r, 0, 1);
    // Подпись считывается после применения локализации.
    auto text = WindowText(d->hdr.hwndFrom);
    if (!GetPropW(w, L"ZylArchive") && GetDlgItem(w, ID_WELCOME))
    {
        // Идентификатор ресурса определяет назначение кнопки.
        const int id = (int)d->hdr.idFrom;
        wchar_t glyph = id == ID_OPEN ? 0xe838 : 0xe710;
        // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
        int dpi = GetDpiForWindow(w);
        // Метрики масштабируются относительно стандартных 96 DPI.
        auto px = [&](int v) { return MulDiv(v, dpi, 96); };
        // Область или ресурс значка выбирается при оформлении текущего элемента.
        RECT icon = r;
        icon.top += px(6);
        icon.bottom = icon.top + px(28);
        r.top = icon.bottom;
        r.bottom -= px(4);
        // Шрифт GDI создаётся для текущего оформления. Его время жизни должно охватывать все операции рисования.
        auto font = CreateFontW(-px(23), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                CLEARTYPE_QUALITY, 0, L"Segoe Fluent Icons");
        // Прежний объект понадобится восстановить, прежде чем освободить заменивший его ресурс.
        auto old = SelectObject(dc, font);
        DrawTextW(dc, &glyph, 1, &icon, DT_VCENTER | DT_CENTER | DT_SINGLELINE);
        SelectObject(dc, old);
        DeleteObject(font);
        DrawTextW(dc, text.c_str(), -1, &r, DT_VCENTER | DT_SINGLELINE | DT_CENTER);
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
