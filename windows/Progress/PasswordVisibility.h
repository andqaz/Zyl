// Кнопка просмотра пароля для диалогов создания и открытия архива.
 // Меняет только маску штатного поля Win32, сохраняя введённый текст и выделение.
#pragma once
#include "Options.h"
#include "FieldLayout.h"
#include "resource.h"

namespace passwordVisibility {
// Размещает строку ввода и кнопку показа внутри общей рамки поля.
inline void Layout(HWND dialog, RECT frame)
{
    auto px = [dpi = GetDpiForWindow(dialog)](int n) { return MulDiv(n, dpi, 96); };
    const int edge = px(2), eyeWidth = px(32);
    int eyeLeft = frame.right - edge - eyeWidth;
    MoveWindow(GetDlgItem(dialog, ID_REVEAL), eyeLeft, frame.top + edge, eyeWidth,
               frame.bottom - frame.top - 2 * edge, TRUE);
    frame.left += px(8);
    frame.right = eyeLeft;
    CenterFieldText(GetDlgItem(dialog, ID_SECRET), frame);
}

// Устанавливает режим отображения и локализованное имя следующего действия.
inline void Set(HWND dialog, const Options &options, bool visible)
{
    HWND edit = GetDlgItem(dialog, ID_SECRET);
    SendMessageW(edit, EM_SETPASSWORDCHAR, visible ? 0 : L'\x25cf', 0);
    SetDlgItemTextW(dialog, ID_REVEAL, options.text(visible ? L"HidePassword" : L"ShowPassword").c_str());
    InvalidateRect(edit, nullptr, TRUE);
    InvalidateRect(GetDlgItem(dialog, ID_REVEAL), nullptr, TRUE);
}

// Отрисовывает глаз с учётом маски, доступности команды и клавиатурного фокуса.
inline void Draw(HWND dialog, const DRAWITEMSTRUCT &item, COLORREF background, COLORREF ink)
{
    HDC dc = item.hDC;
    int saved = SaveDC(dc);
    SetDCBrushColor(dc, background);
    FillRect(dc, &item.rcItem, (HBRUSH)GetStockObject(DC_BRUSH));
    int x = (item.rcItem.left + item.rcItem.right) / 2;
    int y = (item.rcItem.top + item.rcItem.bottom) / 2;
    auto px = [dialog](int n) { return MulDiv(n, GetDpiForWindow(dialog), 96); };
    HPEN pen = CreatePen(PS_SOLID, px(2), (item.itemState & ODS_DISABLED) ? GetSysColor(COLOR_GRAYTEXT) : ink);
    SelectObject(dc, pen);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    POINT lid[] = {{x-px(8),y},{x-px(4),y-px(7)},{x+px(4),y-px(7)},{x+px(8),y},
                   {x+px(4),y+px(7)},{x-px(4),y+px(7)},{x-px(8),y}};
    PolyBezier(dc, lid, 7);
    Ellipse(dc, x-px(2), y-px(2), x+px(2)+1, y+px(2)+1);
    if (!SendDlgItemMessageW(dialog, ID_SECRET, EM_GETPASSWORDCHAR, 0, 0)) {
        MoveToEx(dc, x-px(7), y-px(7), nullptr);
        LineTo(dc, x+px(8), y+px(8));
    }
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) DrawFocusRect(dc, &item.rcItem);
    RestoreDC(dc, saved);
    DeleteObject(pen);
}
}
