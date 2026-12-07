// Показывает вопрос о совпадении имён в UI-потоке окна прогресса. Ответ и флажок
// передаются только текущей операции, без изменения пользовательского профиля.
#include "ExtractMerge.h"
#include "resource.h"
#include <dwmapi.h>
#include <uxtheme.h>

namespace
{
struct DialogState
{
    // Настройки и перевод берутся у извлекающего задания.
    Operation &op;
    // Ответ записывается в запрос, который ожидает рабочий поток.
    ConflictPrompt &prompt;
};

INT_PTR CALLBACK Dialog(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    // Диалог заимствует состояние у вызывающего кода на время обработки сообщений.
    auto state = reinterpret_cast<DialogState *>(GetWindowLongPtrW(w, DWLP_USER));
    if (msg == WM_INITDIALOG)
    {
        state = reinterpret_cast<DialogState *>(lp);
        SetWindowLongPtrW(w, DWLP_USER, lp);
        // Диалог использует тот же язык, что и окно прогресса.
        auto &o = state->op.options;
        SetWindowTextW(w, o.text(L"ConflictCaption").c_str());
        SetDlgItemTextW(w, ID_CONFLICT_PATH, state->prompt.destination.c_str());
        for (auto [id, key] : {std::pair{ID_REPLACE_FILE, L"ConflictReplace"},
                               {ID_SKIP_FILE, L"ConflictSkip"},
                               {ID_KEEP_BOTH, L"ConflictBoth"},
                               {ID_APPLY_ALL, L"ConflictAll"}})
            SetDlgItemTextW(w, id, o.text(key).c_str());
        EnableWindow(GetDlgItem(w, ID_REPLACE_FILE), state->prompt.canReplace);
        // Признак передаётся оконному менеджеру для оформления заголовка.
        BOOL dark = FALSE;
        DwmGetWindowAttribute(GetParent(w), DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        DwmSetWindowAttribute(w, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        for (int id : {ID_REPLACE_FILE, ID_SKIP_FILE, ID_KEEP_BOTH, ID_APPLY_ALL})
            SetWindowTheme(GetDlgItem(w, id), dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        SendMessageW(w, WM_SETICON, ICON_SMALL, SendMessageW(GetParent(w), WM_GETICON, ICON_SMALL, 0));
        SetTimer(w, 1, 150, nullptr);
        SetFocus(GetDlgItem(w, ID_SKIP_FILE));
        return FALSE;
    }
    if (!state)
        return FALSE;
    if (msg == WM_CTLCOLORDLG || msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN)
        return SendMessageW(GetParent(w), msg == WM_CTLCOLORBTN ? WM_CTLCOLORSTATIC : msg, wp, lp);
    if (msg == WM_CLOSE || (msg == WM_TIMER && WaitForSingleObject(state->op.cancel.value, 0) == WAIT_OBJECT_0) ||
        (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL))
    {
        EndDialog(w, IDCANCEL);
        return TRUE;
    }
    if (msg == WM_COMMAND)
    {
        // Команда однозначно определяет выбранный исход конфликта.
        int id = LOWORD(wp);
        if (id != ID_SKIP_FILE && id != ID_KEEP_BOTH && (id != ID_REPLACE_FILE || !state->prompt.canReplace))
            return FALSE;
        state->prompt.choice = id == ID_REPLACE_FILE ? ConflictAction::Replace
                               : id == ID_KEEP_BOTH  ? ConflictAction::KeepBoth
                                                     : ConflictAction::Skip;
        state->prompt.applyAll = IsDlgButtonChecked(w, ID_APPLY_ALL) == BST_CHECKED;
        EndDialog(w, id);
        return TRUE;
    }
    return FALSE;
}
} // namespace

void ShowConflictDialog(HWND owner, Operation &op, ConflictPrompt &prompt)
{
    // Время жизни совпадает с модальным вызовом.
    DialogState state{op, prompt};
    if (WaitForSingleObject(op.cancel.value, 0) == WAIT_TIMEOUT &&
        DialogBoxParamW(nullptr, MAKEINTRESOURCEW(ID_CONFLICT), owner, Dialog, (LPARAM)&state) == -1)
        op.error = op.options.text(L"Error");
}
