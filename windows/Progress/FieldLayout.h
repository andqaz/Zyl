// Общая геометрия однострочных полей нативных диалогов Desktop и Progress.
#pragma once
#include <windows.h>
#include <algorithm>

// Центрирует строку по метрикам выбранного шрифта в координатах родителя.
inline void CenterFieldText(HWND edit, const RECT &area)
{
    HDC dc = GetDC(edit);
    auto previous = SelectObject(dc, (HFONT)SendMessageW(edit, WM_GETFONT, 0, 0));
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    ReleaseDC(edit, dc);
    int height = area.bottom - area.top;
    int line = std::min<int>(height, metrics.tmHeight);
    SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    MoveWindow(edit, area.left, area.top + (height - line + 1) / 2, area.right - area.left, line, TRUE);
}
