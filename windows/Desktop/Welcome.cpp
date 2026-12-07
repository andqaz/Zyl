// Размещает фирменный значок и основные действия по центру пустого окна.
#include "Desktop.h"

void Welcome(HWND w, bool empty, const Options &o)
{
    for (int id : {ID_WELCOME, ID_HINT, ID_BRAND, ID_ABOUT})
        ShowWindow(GetDlgItem(w, id), empty ? SW_SHOWNA : SW_HIDE);
    for (int id : {ID_LIST, ID_PATH, ID_SEARCH, ID_UP, ID_FILE, ID_SAVE, ID_EXTRACT, ID_TEST, ID_STATUS, ID_PROPERTIES,
                   ID_ADD, ID_DELETE, ID_MORE})
        ShowWindow(GetDlgItem(w, id), empty ? SW_HIDE : SW_SHOWNA);
    if (!empty)
        return;
    RECT r;
    GetClientRect(w, &r);
    int dpi = GetDpiForWindow(w);
    auto px = [&](int n) { return MulDiv(n, dpi, 96); };
    int cx = r.right / 2, cy = r.bottom / 2;
    auto move = [&](int id, int x, int y, int width, int height) {
        MoveWindow(GetDlgItem(w, id), x, y, width, height, TRUE);
    };
    SetDlgItemTextW(w, ID_WELCOME, o.text(L"Choose").c_str());
    SetDlgItemTextW(w, ID_HINT, o.text(L"DropArchive").c_str());
    move(ID_PREF, r.right - px(148), px(14), px(134), px(34));
    move(ID_ABOUT, r.right - px(300), px(14), px(146), px(34));
    move(ID_BRAND, cx - 32, cy - px(110), 64, 64);
    move(ID_WELCOME, px(12), cy - px(34), r.right - px(24), px(44));
    move(ID_HINT, px(12), cy + px(17), r.right - px(24), px(28));
    move(ID_OPEN, cx - px(164), cy + px(60), px(158), px(64));
    move(ID_PACK, cx + px(6), cy + px(60), px(158), px(64));
}
