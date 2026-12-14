// Оформляет рамку штатного поля поиска и переключатель кодировки строки состояния.
// Ввод текста, фокус и обработку команд обслуживают стандартные контролы Win32.
#include "ArchiveTools.h"
#include "../Progress/resource.h"

void DrawViewerField(HWND window, const DRAWITEMSTRUCT &item)
{
    HDC dc = item.hDC;
    int saved = SaveDC(dc);
    RECT rect = item.rcItem;
    bool dark = GetPropW(window, L"ZylDark") != nullptr;
    bool hc = GetPropW(window, L"ZylHC") != nullptr;
    auto px = [window](int value) { return MulDiv(value, GetDpiForWindow(window), 96); };
    auto surface = hc ? GetSysColor(COLOR_BTNFACE) : dark ? RGB(32,33,35) : RGB(249,249,249);
    auto edge = hc ? GetSysColor(COLOR_WINDOWTEXT) : dark ? RGB(65,66,68) : RGB(216,217,219);
    auto ink = hc ? GetSysColor(COLOR_BTNTEXT) : dark ? RGB(230,230,230) : RGB(28,30,32);
    auto brush = (HBRUSH)GetStockObject(DC_BRUSH);
    SetDCBrushColor(dc, surface);
    FillRect(dc, &rect, brush);
    SelectObject(dc, GetStockObject(DC_PEN));
    if (item.CtlID == ID_SEARCH_FRAME || item.CtlID == ID_PASSWORD_FRAME || item.CtlID == ID_NAME_FRAME) {
        int editId = item.CtlID == ID_NAME_FRAME ? ID_NEW_NAME : item.CtlID == ID_SEARCH_FRAME ? ID_SEARCH : ID_SECRET;
        auto fill = dark ? RGB(47,47,47) : GetSysColor(COLOR_WINDOW);
        SetDCPenColor(dc, GetFocus() == GetDlgItem(window, editId)
            ? (hc ? GetSysColor(COLOR_HIGHLIGHT) : (COLORREF)(ULONG_PTR)GetPropW(window, L"ZylAccent"))
            : hc ? edge : dark ? RGB(106,108,112) : RGB(155,157,161));
        SelectObject(dc, brush);
        SetDCBrushColor(dc, fill);
        RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, px(10), px(10));
    } else {
        SetDCPenColor(dc, edge);
        MoveToEx(dc, 0, 0, nullptr);
        LineTo(dc, rect.right, 0);
        MoveToEx(dc, 0, px(6), nullptr);
        LineTo(dc, 0, rect.bottom-px(6));
        SetTextColor(dc, ink);
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, (HFONT)SendMessageW(item.hwndItem, WM_GETFONT, 0, 0));
        RECT label{px(12), 1, rect.right-px(28), rect.bottom};
        auto caption = WindowText(item.hwndItem);
        DrawTextW(dc, caption.c_str(), -1, &label, DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        int x = rect.right-px(16), y = rect.bottom/2;
        SetDCPenColor(dc, ink);
        MoveToEx(dc, x-px(3), y+px(1), nullptr);
        LineTo(dc, x, y-px(2));
        LineTo(dc, x+px(4), y+px(2));
        if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
            InflateRect(&rect, -px(3), -px(3));
            DrawFocusRect(dc, &rect);
        }
    }
    RestoreDC(dc, saved);
}
