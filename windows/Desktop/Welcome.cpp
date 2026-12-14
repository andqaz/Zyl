// Размещает фирменный значок и основные действия по центру пустого окна.
#include "Desktop.h"

void Welcome(HWND w, bool empty, const Options &o)
{
    for (int id : {ID_WELCOME, ID_HINT, ID_BRAND, ID_ABOUT})
        ShowWindow(GetDlgItem(w, id), empty ? SW_SHOWNA : SW_HIDE);
    for (int id : {ID_LIST, ID_PATH, ID_SEARCH_ALL, ID_SEARCH, ID_SEARCH_FRAME, ID_UP, ID_FILE, ID_SAVE, ID_SFX, ID_EXTRACT, ID_TEST, ID_STATUS, ID_PROPERTIES,
                   ID_ADD, ID_DELETE, ID_MORE, ID_BATCH, ID_SEP1, ID_SEP2, ID_SEP3, ID_SEP4})
        ShowWindow(GetDlgItem(w, id), empty ? SW_HIDE : SW_SHOWNA);
    if (empty) ShowWindow(GetDlgItem(w, ID_ENCODING), SW_HIDE);
    if (!empty)
        return;
    // Разметка зависит от реальной клиентской области.
    RECT r;
    GetClientRect(w, &r);
    // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
    int dpi = GetDpiForWindow(w);
    // Размеры в логических пикселях переводятся для текущего монитора.
    auto px = [&](int n) { return MulDiv(n, dpi, 96); };
    // Центр клиентской области служит общей привязкой главных действий.
    int cx = r.right / 2, cy = r.bottom / 2;
    // Координаты дочерних элементов остаются относительными к странице.
    auto move = [&](int id, int x, int y, int width, int height) {
        MoveWindow(GetDlgItem(w, id), x, y, width, height, TRUE);
    };
    SetDlgItemTextW(w, ID_WELCOME, o.text(L"Choose").c_str());
    SetDlgItemTextW(w, ID_HINT, o.text(L"DropArchive").c_str());
    const int side = px(36);
    const int inset = px(12);
    int x = inset;
    for (int id : {ID_PREF, ID_HELP, ID_ABOUT})
    {
        ShowWindow(GetDlgItem(w, id), SW_SHOWNA);
        move(id, x, r.bottom - inset - side, side, side);
        x += side + px(4);
    }
    move(ID_BRAND, cx - px(64) / 2, cy - px(110), px(64), px(64));
    move(ID_WELCOME, px(12), cy - px(34), r.right - px(24), px(44));
    move(ID_HINT, px(12), cy + px(17), r.right - px(24), px(28));
    move(ID_OPEN, cx - px(164), cy + px(60), px(158), px(64));
    move(ID_PACK, cx + px(6), cy + px(60), px(158), px(64));
}
