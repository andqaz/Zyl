// Команды просмотрщика для выбора кодировки старого ZIP и ввода нового имени записи.
#include "../Progress/ButtonSize.h"
#include "Desktop.h"
#include "../Progress/FieldLayout.h"
#include "ArchiveTools.h"
#include "PopupTheme.h"
#include "../Progress/UpdateInputs.h"

namespace {
struct Encoding { unsigned page; const wchar_t *name; };
constexpr Encoding encodings[] = {{0,L""},{866,L"DOS 866"},{1251,L"Windows-1251"},{65001,L"UTF-8"},
    {437,L"DOS 437"},{850,L"DOS 850"},{1250,L"Windows-1250"},{1252,L"Windows-1252"},
    {1253,L"Windows-1253"},{1254,L"Windows-1254"},{1255,L"Windows-1255"},{1256,L"Windows-1256"},
    {932,L"Shift-JIS (932)"},{936,L"GBK (936)"},{949,L"Korean (949)"},{950,L"Big5 (950)"}};

std::wstring AutoLabel(const Options &options, const std::wstring &encoding)
{
    auto label = options.text(L"AutoEncoding");
    return encoding.empty() ? label : label + L" (" + encoding + L")";
}

struct RenameInput { const Options &options; std::wstring name; };

void LayoutRenameField(HWND dialog)
{
    RECT area{};
    GetWindowRect(GetDlgItem(dialog, ID_NAME_FRAME), &area);
    MapWindowPoints(nullptr, dialog, reinterpret_cast<POINT *>(&area), 2);
    InflateRect(&area, -MulDiv(8, GetDpiForWindow(dialog), 96), 0);
    CenterFieldText(GetDlgItem(dialog, ID_NEW_NAME), area);
}

INT_PTR CALLBACK RenameDialog(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    auto input = reinterpret_cast<RenameInput *>(GetWindowLongPtrW(w, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        input = reinterpret_cast<RenameInput *>(lp);
        SetWindowLongPtrW(w, DWLP_USER, lp);
        SetWindowTextW(w, input->options.text(L"RenameEntry").c_str());
        SetDlgItemTextW(w, ID_NEW_NAME, input->name.c_str());
        SetDlgItemTextW(w, IDCANCEL, input->options.text(L"Cancel").c_str());
        ApplyTheme(w, input->options);
        LayoutDialogButtons(w, {IDOK, IDCANCEL});
        LayoutRenameField(w);
        SetFocus(GetDlgItem(w, ID_NEW_NAME));
        SendDlgItemMessageW(w, ID_NEW_NAME, EM_SETSEL, 0, -1);
        return FALSE;
    }
    if (msg == WM_DPICHANGED) PostMessageW(w, WM_APP, 0, 0);
    if (msg == WM_APP) { LayoutRenameField(w); return TRUE; }
    if (msg == WM_DRAWITEM && wp == ID_NAME_FRAME) {
        DrawViewerField(w, *reinterpret_cast<DRAWITEMSTRUCT *>(lp));
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == ID_NAME_FRAME) {
        SetFocus(GetDlgItem(w, ID_NEW_NAME));
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == ID_NEW_NAME &&
        (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS))
        InvalidateRect(GetDlgItem(w, ID_NAME_FRAME), nullptr, FALSE);
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
        auto name = WindowText(GetDlgItem(w, ID_NEW_NAME));
        try {
            if (name.find_first_of(L"/\\") != name.npos) throw std::invalid_argument("path");
            MemberPath(name);
        } catch (const std::exception &) {
            MessageBoxW(w, input->options.text(L"Invalid").c_str(), L"Zyl", MB_ICONWARNING);
            return TRUE;
        }
        input->name = std::move(name);
        EndDialog(w, IDOK);
        return TRUE;
    }
    if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
        EndDialog(w, IDCANCEL);
        return TRUE;
    }
    return input ? Palette(w, msg, wp, lp) : FALSE;
}
}

std::wstring EncodingCaption(unsigned page, const std::wstring &automatic, const Options &options)
{
    for (const auto &e : encodings)
        if (e.page == page) return options.text(L"Encoding") + L": " + (page ? e.name : AutoLabel(options, automatic));
    return {};
}

unsigned PickEncoding(HWND w, unsigned page, const std::wstring &automatic, const Options &options)
{
    HMENU menu = CreatePopupMenu();
    if (!menu) return page;
    const auto autoLabel = AutoLabel(options, automatic);
    for (UINT i = 0; i < std::size(encodings); ++i)
        AppendMenuW(menu, MF_STRING | (encodings[i].page == page ? MF_CHECKED : 0), i+1,
                    encodings[i].page ? encodings[i].name : autoLabel.c_str());
    RECT anchor{};
    GetWindowRect(GetDlgItem(w, ID_ENCODING), &anchor);
    auto selected = TrackArchivePopup(w, menu, {anchor.right, anchor.top}, TPM_RIGHTALIGN | TPM_BOTTOMALIGN, true);
    DestroyMenu(menu);
    return selected && selected <= std::size(encodings) ? encodings[selected-1].page : page;
}

std::wstring PickMemberName(HWND w, const Options &options, const std::wstring &leaf)
{
    RenameInput input{options,leaf};
    return DialogBoxParamW(nullptr, MAKEINTRESOURCEW(ID_RENAME_DIALOG), w, RenameDialog, (LPARAM)&input) == IDOK ?
           input.name : std::wstring{};
}
