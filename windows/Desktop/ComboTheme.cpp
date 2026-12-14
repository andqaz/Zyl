// Оформляет поле и список стандартного ComboBox, сохраняя клавиатурное управление и UI Automation.
#include "Desktop.h"
#include "../Progress/SystemAccent.h"
#include <commctrl.h>
#include <dwmapi.h>

static COLORREF Surface(HWND parent)
{
    return GetPropW(parent, L"ZylDark") ? RGB(47, 47, 47) : GetSysColor(COLOR_WINDOW);
}

static COLORREF TextColor(HWND parent)
{
    return GetPropW(parent, L"ZylDark") ? RGB(245, 245, 245) : GetSysColor(COLOR_WINDOWTEXT);
}

static std::wstring Item(HWND box, int index)
{
    // Запрошенная длина не включает завершающий нуль.
    int len = (int)SendMessageW(box, CB_GETLBTEXTLEN, index, 0);
    if (len == CB_ERR)
        return {};
    // Подпись выбирается из модели стандартного ComboBox.
    std::wstring value(len + 1, L'\0');
    SendMessageW(box, CB_GETLBTEXT, index, (LPARAM)value.data());
    value.resize(len);
    return value;
}

static void Paint(HWND box, HDC dc)
{
    // Тему хранит владелец контрола.
    HWND parent = GetParent(box);
    // Режим оформления определяется настройкой приложения.
    bool dark = GetPropW(parent, L"ZylDark");
    // Клиентская область ограничивает рамку и содержимое.
    RECT r;
    GetClientRect(box, &r);
    // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
    int dpi = GetDpiForWindow(box);
    // Логические координаты заданы для 96 DPI.
    auto px = [&](int n) { return MulDiv(n, dpi, 96); };
    // Пока сохранён этот уровень DC, обработчик может менять шрифт, перо и цвета, не затрагивая следующую отрисовку.
    int saved = SaveDC(dc);
    // Общий объект GDI принадлежит системе. Удалять его при выходе из обработчика нельзя.
    auto brush = GetStockObject(DC_BRUSH);
    SelectObject(dc, brush);
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, dark ? RGB(32, 33, 35) : RGB(249, 249, 249));
    FillRect(dc, &r, (HBRUSH)brush);
    // Состояние клавиатурного фокуса остаётся видимым.
    bool focus = GetFocus() == box;
    // Цвет Win32 хранится в формате COLORREF, который ожидают функции GDI.
    COLORREF accent = (COLORREF)(ULONG_PTR)GetPropW(parent, L"ZylAccent");
    SetDCPenColor(dc, focus ? accent : dark ? RGB(78, 78, 78) : RGB(197, 197, 197));
    SetDCBrushColor(dc, Surface(parent));
    RoundRect(dc, 0, 0, r.right, r.bottom, px(8), px(8));
    SetTextColor(dc, TextColor(parent));
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, (HFONT)SendMessageW(box, WM_GETFONT, 0, 0));
    // Подпись должна оставлять место стрелке раскрытия.
    RECT label = r;
    label.left += px(8);
    label.right -= px(25);
    // Подпись выбирается из модели стандартного ComboBox.
    auto value = Item(box, (int)SendMessageW(box, CB_GETCURSEL, 0, 0));
    DrawTextW(dc, value.c_str(), -1, &label, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    // Центр стрелки привязывается к правому краю контрола.
    int x = r.right - px(13), y = r.bottom / 2;
    SetDCPenColor(dc, TextColor(parent));
    MoveToEx(dc, x - px(4), y - px(2), nullptr);
    LineTo(dc, x, y + px(2));
    LineTo(dc, x + px(4), y - px(2));
    RestoreDC(dc, saved);
}

static LRESULT CALLBACK Field(HWND box, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR)
{
    if (!GetPropW(GetParent(box), L"ZylHC"))
    {
        if (msg == WM_PAINT)
        {
            // BeginPaint заполняет область обновления. Та же структура передаётся в EndPaint.
            PAINTSTRUCT ps;
            // Контекст получен только на время WM_PAINT.
            auto dc = BeginPaint(box, &ps);
            Paint(box, dc);
            EndPaint(box, &ps);
            return 0;
        }
        if (msg == WM_PRINTCLIENT)
        {
            Paint(box, (HDC)wp);
            return 0;
        }
    }
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(box, Field, id);
    // Результат штатного обработчика сохраняет встроенное поведение контрола.
    auto result = DefSubclassProc(box, msg, wp, lp);
    if (msg == CB_SETCURSEL || msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_KEYUP || msg == WM_LBUTTONUP ||
        msg == WM_MOUSEWHEEL)
        InvalidateRect(box, nullptr, FALSE);
    return result;
}

void ThemeCombo(HWND box)
{
    SetWindowSubclass(box, Field, 1, 0);
    COMBOBOXINFO info{sizeof(info)};
    if (GetComboBoxInfo(box, &info)) {
        // Композитор рисует рамку вместе со сглаженными углами. Маска GDI
        // обрезала собственную рамку списка и оставляла ступеньки на дуге.
        HWND dialog = GetParent(box);
        const bool contrast = GetPropW(dialog, L"ZylHC") != nullptr;
        const auto corners = contrast ? DWMWCP_DEFAULT : DWMWCP_ROUNDSMALL;
        const COLORREF border = contrast ? DWMWA_COLOR_DEFAULT :
            GetPropW(dialog, L"ZylDark") ? RGB(78, 78, 78) : RGB(197, 197, 197);
        // Список сам показывает строки. Дополнительный переход окна у композитора
        // визуально отделяет появление рамки от появления содержимого.
        const BOOL disableTransition = TRUE;
        DwmSetWindowAttribute(info.hwndList, DWMWA_TRANSITIONS_FORCEDISABLED,
                              &disableTransition, sizeof(disableTransition));
        DwmSetWindowAttribute(info.hwndList, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        DwmSetWindowAttribute(info.hwndList, DWMWA_BORDER_COLOR, &border, sizeof(border));
    }
    // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
    int h = MulDiv(23, GetDpiForWindow(box), 96);
    SendMessageW(box, CB_SETITEMHEIGHT, (WPARAM)-1, h);
    SendMessageW(box, CB_SETITEMHEIGHT, 0, h);
}

INT_PTR ComboItem(HWND parent, const DRAWITEMSTRUCT &d)
{
    if (d.itemID == UINT(-1))
        return TRUE;
    // Режим высокой контрастности определяет, можно ли применять собственную палитру.
    bool high = GetPropW(parent, L"ZylHC"), selected = d.itemState & ODS_SELECTED;
    // Выбранная строка использует системный акцент.
    auto accent = (COLORREF)(ULONG_PTR)GetPropW(parent, L"ZylAccent");
    // Выделение и высокая контрастность учитываются при заливке.
    auto bg = selected ? accent : high ? GetSysColor(COLOR_WINDOW) : Surface(parent);
    // Цвет подписи выбирается в паре с фоном строки.
    auto fg = selected ? (high ? GetSysColor(COLOR_HIGHLIGHTTEXT) : AccentText())
              : high   ? GetSysColor(COLOR_WINDOWTEXT)
                       : TextColor(parent);
    // Пока сохранён этот уровень DC, обработчик может менять шрифт, перо и цвета, не затрагивая следующую отрисовку.
    int saved = SaveDC(d.hDC);
    SetDCBrushColor(d.hDC, bg);
    FillRect(d.hDC, &d.rcItem, (HBRUSH)GetStockObject(DC_BRUSH));
    SetTextColor(d.hDC, fg);
    SetBkMode(d.hDC, TRANSPARENT);
    // Клиентская область ограничивает рамку и содержимое.
    auto r = d.rcItem;
    r.left += MulDiv(8, GetDpiForWindow(parent), 96);
    // Текст запрашивается по индексу именно отрисовываемого элемента.
    auto s = Item(d.hwndItem, d.itemID);
    DrawTextW(d.hDC, s.c_str(), -1, &r, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    RestoreDC(d.hDC, saved);
    return TRUE;
}
