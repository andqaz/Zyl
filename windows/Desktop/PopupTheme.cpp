// Оформляет нативное меню Win32. Оболочка управляет навигацией и закрытием,
// а подписи для экранных дикторов сохраняются через MSAAMENUINFO.
#include "PopupTheme.h"
#include "ArchiveTools.h"
#include <oleacc.h>
#include <dwmapi.h>
#include <vector>

namespace
{
struct MenuRow
{
    // Описание MSAA сохраняет доступность при пользовательской отрисовке.
    MSAAMENUINFO accessible{};
    // Строка должна жить до завершения показа меню.
    std::wstring label;
    // Пункту сопоставлен глиф, его область отводится слева от подписи.
    wchar_t icon{};
    // Разделителю не нужны ни текст, ни действие.
    bool separator{};
    // Глиф рисуется шрифтом системных значков.
    HFONT iconFont{};
};
// У HMENU нет постоянного HWND. Оформляем системное окно при первом показе,
 // пока управление находится внутри TrackPopupMenuEx на потоке просмотрщика.
LRESULT CALLBACK RoundPopup(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION) {
        const auto &event = *reinterpret_cast<CWPSTRUCT *>(lp);
        if (event.message == WM_WINDOWPOSCHANGING &&
            (reinterpret_cast<WINDOWPOS *>(event.lParam)->flags & SWP_SHOWWINDOW)) {
            wchar_t cls[32]{};
            GetClassNameW(event.hwnd, cls, 32);
            if (!wcscmp(cls, L"#32768")) {
                const auto corners = DWMWCP_ROUNDSMALL;
                DwmSetWindowAttribute(event.hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}
} // namespace

UINT TrackArchivePopup(HWND owner, HMENU menu, POINT position, UINT alignment, bool rounded)
{
    // Точка показа общая для системного и оформленного меню.
    auto show = [&] {
        auto hook = rounded && !GetPropW(owner, L"ZylHC") ?
            SetWindowsHookExW(WH_CALLWNDPROC, RoundPopup, nullptr, GetCurrentThreadId()) : nullptr;
        auto result = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | alignment | (rounded ? TPM_NOANIMATION : 0), position.x, position.y, owner, nullptr);
        if (hook) UnhookWindowsHookEx(hook);
        return result;
    };
    if (GetPropW(owner, L"ZylHC"))
        return show();
    // Сведения хранятся для каждого пункта на всё время показа.
    const int count = GetMenuItemCount(menu);
    if (count <= 0)
        return 0;
    // Палитра берётся с владельца меню.
    const bool dark = GetPropW(owner, L"ZylDark") != nullptr;
    // Кисть задаёт заливку при обработке системных сообщений рисования.
    HBRUSH background = CreateSolidBrush(dark ? RGB(32, 33, 35) : RGB(249, 249, 249));
    // Фон меню устанавливается через MENUINFO.
    MENUINFO style{sizeof(style)};
    style.fMask = MIM_BACKGROUND;
    style.hbrBack = background;
    SetMenuInfo(menu, &style);

    std::vector<MenuRow> rows(count);
    // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
    HFONT icons = CreateFontW(-MulDiv(16, GetDpiForWindow(owner), 96), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0,
                              0, CLEARTYPE_QUALITY, 0, L"Segoe Fluent Icons");
    // Порядок строк совпадает с текущим порядком команд.
    for (int i = 0; i < count; ++i)
    {
        // Данные строки доступны по itemData при измерении и рисовании.
        auto &row = rows[i];
        // MENUITEMINFO связывает системный пункт с его оформлением.
        MENUITEMINFOW item{sizeof(item)};
        item.fMask = MIIM_FTYPE | MIIM_ID | MIIM_STRING | MIIM_STATE;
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
        row.icon = item.fState & MFS_CHECKED ? 0xe73e : ArchiveGlyph(item.wID);
        row.iconFont = icons;
        item.fMask = MIIM_FTYPE | MIIM_DATA;
        item.fType |= MFT_OWNERDRAW;
        item.dwItemData = reinterpret_cast<ULONG_PTR>(&row);
        SetMenuItemInfoW(menu, i, TRUE, &item);
    }
    // Код команды сохраняется до освобождения ресурсов меню.
    UINT result = show();
    // После закрытия HMENU ещё принадлежит вызывающей стороне.
    for (int i = 0; i < count; ++i)
    {
        // MENUITEMINFO связывает системный пункт с его оформлением.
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
    // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
    auto px = [&](int value) { return MulDiv(value, GetDpiForWindow(owner), 96); };
    // Шрифт владельца нужен для измерения переведённых подписей.
    HFONT font = (HFONT)SendMessageW(owner, WM_GETFONT, 0, 0);
    if (message == WM_MEASUREITEM)
    {
        // Система ожидает размеры в полях этой структуры.
        auto &m = *reinterpret_cast<MEASUREITEMSTRUCT *>(data);
        if (m.CtlType != ODT_MENU || !m.itemData)
            return false;
        // Данные строки доступны по itemData при измерении и рисовании.
        auto &row = *reinterpret_cast<MenuRow *>(m.itemData);
        // Контекст, полученный у окна, нужно вернуть через ReleaseDC.
        HDC dc = GetDC(owner);
        // Прежний объект понадобится восстановить, прежде чем освободить заменивший его ресурс.
        auto old = SelectObject(dc, font);
        // Измеренный текст определяет ширину пункта вместе с полем для значка.
        SIZE size{};
        GetTextExtentPoint32W(dc, row.label.c_str(), (int)row.label.size(), &size);
        SelectObject(dc, old);
        ReleaseDC(owner, dc);
        m.itemWidth = px(50) + size.cx;
        m.itemHeight = row.separator ? px(9) : std::max(px(32), int(size.cy) + px(10));
        return true;
    }
    // Контекст передан системой на время WM_DRAWITEM.
    auto &d = *reinterpret_cast<DRAWITEMSTRUCT *>(data);
    if (d.CtlType != ODT_MENU || !d.itemData)
        return false;
    // Данные строки доступны по itemData при измерении и рисовании.
    auto &row = *reinterpret_cast<MenuRow *>(d.itemData);
    // Палитра берётся с владельца меню.
    bool dark = GetPropW(owner, L"ZylDark") != nullptr;
    // Недоступную команду показываем приглушённой.
    bool disabled = d.itemState & (ODS_DISABLED | ODS_GRAYED);
    // Акцент рисуется только у доступного пункта.
    bool selected = !disabled && (d.itemState & ODS_SELECTED);
    // Область рисования ограничена текущим пунктом.
    HDC dc = d.hDC;
    // Пока сохранён этот уровень DC, обработчик может менять шрифт, перо и цвета, не затрагивая следующую отрисовку.
    int saved = SaveDC(dc);
    // Общий объект GDI принадлежит системе. Удалять его при выходе из обработчика нельзя.
    auto brush = (HBRUSH)GetStockObject(DC_BRUSH);
    // Границы пункта задаёт Windows.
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
        // Пункту сопоставлен глиф, его область отводится слева от подписи.
        RECT icon = d.rcItem;
        icon.left += px(9);
        icon.right = icon.left + px(21);
        SelectObject(dc, row.iconFont);
        DrawTextW(dc, &row.icon, 1, &icon, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        // Подпись отступает от колонки значков.
        RECT text = d.rcItem;
        text.left += px(39);
        text.right -= px(9);
        SelectObject(dc, font);
        DrawTextW(dc, row.label.c_str(), -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    RestoreDC(dc, saved);
    return true;
}
