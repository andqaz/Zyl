// Запрашивает пароль в модальном диалоге перед повторным запуском распаковки.
#include "Operation.h"
#include "resource.h"

static INT_PTR CALLBACK Password(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    // Диалог заимствует состояние у вызывающего кода на время обработки сообщений.
    auto *op = reinterpret_cast<Operation *>(GetWindowLongPtrW(dlg, DWLP_USER));
    if (msg == WM_INITDIALOG)
    {
        op = reinterpret_cast<Operation *>(lp);
        SetWindowLongPtrW(dlg, DWLP_USER, lp);
        SetWindowTextW(dlg, op->options.text(L"Pass").c_str());
        SetDlgItemTextW(dlg, ID_PROMPT, op->options.text(L"PasswordHint").c_str());
        SetDlgItemTextW(dlg, IDOK, op->options.text(L"Unlock").c_str());
        SetDlgItemTextW(dlg, IDCANCEL, op->options.text(L"Cancel").c_str());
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
           !op.password.empty();
}
