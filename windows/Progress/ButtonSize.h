// Размещает локализованные кнопки действий в диалогах Desktop и Progress.
// Координаты строки задаёт ресурс, размер подписи определяется шрифтом кнопки.
#pragma once
#include <windows.h>
#include <initializer_list>
#include <string>

enum class ButtonAlign { Right, Left, Center };

// Измеряет подписи после локализации и выравнивает ряд с учётом DPI окна.
// Для одиночной кнопки можно сохранить левый край или центрировать её в диалоге.
inline void LayoutDialogButtons(HWND dialog, std::initializer_list<int> ids, ButtonAlign align = ButtonAlign::Right)
{
    if (!ids.size()) return;
    auto px = [dpi = GetDpiForWindow(dialog)](int n) { return MulDiv(n, dpi, 96); };
    const int padding = px(20), height = px(32), gap = px(8);
    RECT anchor{};
    GetWindowRect(GetDlgItem(dialog, *(ids.end() - 1)), &anchor);
    MapWindowPoints(nullptr, dialog, reinterpret_cast<POINT *>(&anchor), 2);
    RECT client{};
    GetClientRect(dialog, &client);
    int right = anchor.right;
    for (auto it = ids.end(); it != ids.begin();) {
        HWND button = GetDlgItem(dialog, *--it);
        std::wstring label(GetWindowTextLengthW(button) + 1, L'\0');
        label.resize(GetWindowTextW(button, label.data(), static_cast<int>(label.size())));
        HDC dc = GetDC(button);
        auto old = SelectObject(dc, (HFONT)SendMessageW(button, WM_GETFONT, 0, 0));
        SIZE text{};
        GetTextExtentPoint32W(dc, label.data(), static_cast<int>(label.size()), &text);
        SelectObject(dc, old);
        ReleaseDC(button, dc);
        int width = text.cx + 2 * padding;
        int left = right - width;
        if (align == ButtonAlign::Left) left = anchor.left;
        if (align == ButtonAlign::Center) left = (client.right - width) / 2;
        MoveWindow(button, left, anchor.top, width, height, TRUE);
        right = left - gap;
    }
}
