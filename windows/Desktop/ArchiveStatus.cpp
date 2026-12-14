// Оформляет стандартную трёхсекционную строку состояния просмотрщика в цветах окна.
// Текст хранится в самом контроле и остаётся доступным средствам автоматизации Windows.
#include "ArchiveTools.h"

static LRESULT CALLBACK PaintStatus(HWND bar, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR)
{
    // Тема строки состояния хранится у окна-владельца.
    HWND parent = GetParent(bar);
    if ((msg == WM_PAINT || msg == WM_PRINTCLIENT) && !GetPropW(parent, L"ZylHC"))
    {
        // BeginPaint заполняет область обновления. Та же структура передаётся в EndPaint.
        PAINTSTRUCT paint{};
        // При WM_PRINTCLIENT контекст предоставляет вызывающая сторона.
        HDC dc = msg == WM_PAINT ? BeginPaint(bar, &paint) : (HDC)wp;
        // Пока сохранён этот уровень DC, обработчик может менять шрифт, перо и цвета, не затрагивая следующую отрисовку.
        int saved = SaveDC(dc);
        // Строка состояния занимает всю ширину окна.
        RECT bounds{};
        GetClientRect(bar, &bounds);
        // Палитра следует сохранённой теме родителя.
        bool dark = GetPropW(parent, L"ZylDark") != nullptr;
        // Общий объект GDI принадлежит системе. Удалять его при выходе из обработчика нельзя.
        auto brush = (HBRUSH)GetStockObject(DC_BRUSH);
        SetDCBrushColor(dc, dark ? RGB(32, 33, 35) : RGB(249, 249, 249));
        FillRect(dc, &bounds, brush);
        SetDCBrushColor(dc, dark ? RGB(65, 66, 68) : RGB(216, 217, 219));
        // Верхняя линия отделяет список от статуса.
        RECT top{0, 0, bounds.right, 1};
        FillRect(dc, &top, brush);
        SetTextColor(dc, dark ? RGB(230, 230, 230) : GetSysColor(COLOR_WINDOWTEXT));
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, (HFONT)SendMessageW(parent, WM_GETFONT, 0, 0));
        // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
        int pad = MulDiv(12, GetDpiForWindow(bar), 96);
        // Каждой секции соответствует отдельная подпись контрола.
        for (int i = 0; i < 3; ++i)
        {
            // Границы секции сообщает стандартная строка состояния.
            RECT part{};
            if (!SendMessageW(bar, SB_GETRECT, i, (LPARAM)&part))
                continue;
            if (i)
            {
                // У вертикального разделителя оставлен отступ от краёв.
                RECT divider{part.left, pad / 2, part.left + 1, bounds.bottom - pad / 2};
                FillRect(dc, &divider, brush);
            }
            // Длина запрашивается у контрола перед чтением текста.
            std::wstring label(LOWORD(SendMessageW(bar, SB_GETTEXTLENGTHW, i, 0)) + 1, L'\0');
            SendMessageW(bar, SB_GETTEXTW, i, (LPARAM)label.data());
            part.left += pad;
            part.right -= pad;
            DrawTextW(dc, label.c_str(), -1, &part,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
        RestoreDC(dc, saved);
        if (msg == WM_PAINT)
            EndPaint(bar, &paint);
        return 0;
    }
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(bar, PaintStatus, id);
    return DefSubclassProc(bar, msg, wp, lp);
}

void InitArchiveStatus(HWND bar)
{
    // Последняя секция с границей минус один растягивается до края.
    int parts[] = {1, 2, -1};
    SendMessageW(bar, SB_SETPARTS, 3, (LPARAM)parts);
    SetWindowSubclass(bar, PaintStatus, 1, 0);
}
