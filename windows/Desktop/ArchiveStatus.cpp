// Оформляет стандартную трёхсекционную строку состояния просмотрщика в цветах окна.
// Текст хранится в самом контроле и остаётся доступным средствам автоматизации Windows.
#include "ArchiveTools.h"

static LRESULT CALLBACK PaintStatus(HWND bar, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR)
{
    HWND parent = GetParent(bar);
    if ((msg == WM_PAINT || msg == WM_PRINTCLIENT) && !GetPropW(parent, L"ZylHC"))
    {
        PAINTSTRUCT paint{};
        HDC dc = msg == WM_PAINT ? BeginPaint(bar, &paint) : (HDC)wp;
        int saved = SaveDC(dc);
        RECT bounds{};
        GetClientRect(bar, &bounds);
        bool dark = GetPropW(parent, L"ZylDark") != nullptr;
        auto brush = (HBRUSH)GetStockObject(DC_BRUSH);
        SetDCBrushColor(dc, dark ? RGB(32, 33, 35) : RGB(249, 249, 249));
        FillRect(dc, &bounds, brush);
        SetDCBrushColor(dc, dark ? RGB(65, 66, 68) : RGB(216, 217, 219));
        RECT top{0, 0, bounds.right, 1};
        FillRect(dc, &top, brush);
        SetTextColor(dc, dark ? RGB(230, 230, 230) : GetSysColor(COLOR_WINDOWTEXT));
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, (HFONT)SendMessageW(parent, WM_GETFONT, 0, 0));
        int pad = MulDiv(12, GetDpiForWindow(bar), 96);
        for (int i = 0; i < 3; ++i)
        {
            RECT part{};
            if (!SendMessageW(bar, SB_GETRECT, i, (LPARAM)&part))
                continue;
            if (i)
            {
                RECT divider{part.left, pad / 2, part.left + 1, bounds.bottom - pad / 2};
                FillRect(dc, &divider, brush);
            }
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
    int parts[] = {1, 2, -1};
    SendMessageW(bar, SB_SETPARTS, 3, (LPARAM)parts);
    SetWindowSubclass(bar, PaintStatus, 1, 0);
}
