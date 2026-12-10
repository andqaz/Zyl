// Показывает вопрос о совпадении имён в UI-потоке окна прогресса. Ответ и флажок
// передаются только текущей операции, без изменения пользовательского профиля.
#include "ButtonSize.h"
#include "ExtractMerge.h"
#include "resource.h"
#include <algorithm>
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

// Штатный многострочный Edit переносит даже длинное имя без пробелов.
// Измеряем его реальные строки после установки ширины и шрифта. Прокрутка
// нужна лишь тогда, когда путь целиком выше рабочей области монитора.
void LayoutConflict(HWND dialog)
{
    auto px = [dpi = GetDpiForWindow(dialog)](int n) { return MulDiv(n, dpi, 96); };
    const int margin = px(13), gap = px(12);
    RECT client{}, window{};
    GetClientRect(dialog, &client);
    GetWindowRect(dialog, &window);
    int width = client.right - 2 * margin;
    int chrome = window.bottom - window.top - client.bottom;
    HWND field = GetDlgItem(dialog, ID_CONFLICT_PATH);
    HDC dc = GetDC(field);
    auto old = SelectObject(dc, (HFONT)SendMessageW(field, WM_GETFONT, 0, 0));
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, old);
    ReleaseDC(field, dc);
    int line = metrics.tmHeight;
    MoveWindow(field, margin, margin, width, line + px(2), FALSE);
    ShowScrollBar(field, SB_VERT, FALSE);
    SendMessageW(field, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    const int lines = static_cast<int>(SendMessageW(field, EM_GETLINECOUNT, 0, 0));
    const int checkHeight = std::max(line, px(20));
    LayoutDialogButtons(dialog, {ID_REPLACE_FILE, ID_SKIP_FILE, ID_KEEP_BOTH});
    RECT button{};
    GetWindowRect(GetDlgItem(dialog, ID_KEEP_BOTH), &button);
    int buttonHeight = button.bottom - button.top;
    int fixed = chrome + margin * 2 + gap * 2 + checkHeight + buttonHeight;
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(dialog, MONITOR_DEFAULTTONEAREST), &monitor);
    RECT work = monitor.rcWork;
    int wanted = lines * line + px(2);
    int pathHeight = std::min(wanted, std::max(line, int(work.bottom - work.top) - fixed));
    int height = fixed + pathHeight;
    int top = std::clamp(int(window.top + (window.bottom - window.top - height) / 2),
                         int(work.top), std::max(int(work.top), int(work.bottom) - height));
    SetWindowPos(dialog, nullptr, window.left, top, window.right - window.left, height, SWP_NOZORDER | SWP_NOACTIVATE);
    MoveWindow(field, margin, margin, width, pathHeight, TRUE);
    ShowScrollBar(field, SB_VERT, wanted > pathHeight);
    int y = margin + pathHeight + gap;
    MoveWindow(GetDlgItem(dialog, ID_APPLY_ALL), margin, y, width, checkHeight, TRUE);
    y += checkHeight + gap;
    int right = client.right - margin;
    for (int id : {ID_KEEP_BOTH, ID_SKIP_FILE, ID_REPLACE_FILE}) {
        HWND control = GetDlgItem(dialog, id);
        GetWindowRect(control, &button);
        int buttonWidth = button.right - button.left;
        MoveWindow(control, right - buttonWidth, y, buttonWidth, buttonHeight, TRUE);
        right -= buttonWidth + px(8);
    }
}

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
        LayoutConflict(w);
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
    if (msg == WM_DPICHANGED) PostMessageW(w, WM_APP, 0, 0);
    if (msg == WM_APP) { LayoutConflict(w); return TRUE; }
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
