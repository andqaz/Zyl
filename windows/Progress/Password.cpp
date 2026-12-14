// Запрашивает пароль в модальном диалоге перед повторным запуском распаковки.
#include "ButtonSize.h"
#include "Operation.h"
#include "PasswordVisibility.h"

static void LayoutPassword(HWND dialog)
{
    RECT frame{};
    GetWindowRect(GetDlgItem(dialog, ID_UNLOCK_FRAME), &frame);
    MapWindowPoints(nullptr, dialog, reinterpret_cast<POINT *>(&frame), 2);
    passwordVisibility::Layout(dialog, frame);
}

static INT_PTR CALLBACK Password(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    // Диалог заимствует состояние у вызывающего кода на время обработки сообщений.
    auto *op = reinterpret_cast<Operation *>(GetWindowLongPtrW(dlg, DWLP_USER));
    if (msg == WM_INITDIALOG)
    {
        op = reinterpret_cast<Operation *>(lp);
        SetWindowLongPtrW(dlg, DWLP_USER, lp);
        passwordVisibility::Set(dlg, op->options, false);
        SetWindowTextW(dlg, op->options.text(L"Pass").c_str());
        SetDlgItemTextW(dlg, ID_PROMPT, op->options.text(L"PasswordHint").c_str());
        SetDlgItemTextW(dlg, IDOK, op->options.text(L"Unlock").c_str());
        SetDlgItemTextW(dlg, IDCANCEL, op->options.text(L"Cancel").c_str());
        LayoutPassword(dlg);
        LayoutDialogButtons(dlg, {IDOK, IDCANCEL});
        // Отмена владельца может прийти между проверкой события и созданием диалога.
        SetTimer(dlg, 1, 100, nullptr);
        return TRUE;
    }
    if (msg == WM_TIMER && op && WaitForSingleObject(op->cancel.value, 0) == WAIT_OBJECT_0) {
        EndDialog(dlg, IDCANCEL);
        return TRUE;
    }
    if (msg == WM_DPICHANGED) PostMessageW(dlg, WM_APP, 0, 0);
    if (msg == WM_APP) { LayoutPassword(dlg); return TRUE; }
    if (msg == WM_DRAWITEM && wp == ID_UNLOCK_FRAME) {
        const auto &item = *reinterpret_cast<DRAWITEMSTRUCT *>(lp);
        auto dc = item.hDC;
        int saved = SaveDC(dc);
        FillRect(dc, &item.rcItem, GetSysColorBrush(COLOR_BTNFACE));
        SelectObject(dc, GetSysColorBrush(COLOR_WINDOW));
        SelectObject(dc, GetStockObject(DC_PEN));
        SetDCPenColor(dc, GetSysColor(GetFocus() == GetDlgItem(dlg, ID_SECRET) ? COLOR_HIGHLIGHT : COLOR_WINDOWFRAME));
        int diameter = MulDiv(10, GetDpiForWindow(dlg), 96);
        RoundRect(dc, 0, 0, item.rcItem.right, item.rcItem.bottom, diameter, diameter);
        RestoreDC(dc, saved);
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == ID_UNLOCK_FRAME) {
        SetFocus(GetDlgItem(dlg, ID_SECRET));
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == ID_SECRET &&
        (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS))
        InvalidateRect(GetDlgItem(dlg, ID_UNLOCK_FRAME), nullptr, FALSE);
    if (msg == WM_DRAWITEM && wp == ID_REVEAL) {
        passwordVisibility::Draw(dlg, *reinterpret_cast<DRAWITEMSTRUCT *>(lp), GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_WINDOWTEXT));
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == ID_REVEAL && HIWORD(wp) == BN_CLICKED) {
        passwordVisibility::Set(dlg, op->options, SendDlgItemMessageW(dlg, ID_SECRET, EM_GETPASSWORDCHAR, 0, 0) != 0);
        return TRUE;
    }
    if (msg == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL))
    {
        if (LOWORD(wp) == IDOK)
        {
            // Поле ввода принадлежит модальному окну запроса.
            auto edit = GetDlgItem(dlg, ID_SECRET);
            // Временный UTF-16 буфер включает место для завершающего нуля.
            std::wstring value(GetWindowTextLengthW(edit) + 1, L'\0');
            // Фактическая длина пароля исключает завершающий нуль.
            const int copied = GetWindowTextW(edit, value.data(), static_cast<int>(value.size()));
            value.resize(copied);
            op->password = std::move(value);
        }
        EndDialog(dlg, LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}

bool RequestPassword(HWND parent, Operation &op)
{
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_PASSWORD), parent, Password,
                           reinterpret_cast<LPARAM>(&op)) == IDOK &&
           !op.password.empty() && WaitForSingleObject(op.cancel.value, 0) == WAIT_TIMEOUT;
}
