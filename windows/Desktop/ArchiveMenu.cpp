// Формирует системное меню списка по месту вызова и передаёт действия существующим командам просмотрщика.
#include "ArchiveTools.h"
#include "ArchiveIndex.h"
#include "PopupTheme.h"

void ShowArchiveMenu(HWND window, POINT at, const Options &options, const ArchiveRows &rows, bool allowExternal)
{
    // Список определяет выбор и координаты вызова меню.
    HWND list = GetDlgItem(window, ID_LIST);
    // При вызове с клавиатуры опираемся на фокус, при щелчке — на попадание курсора.
    int row;
    if (at.x == -1 && at.y == -1)
    {
        row = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
        // Меню с клавиатуры привязывается к подписи или заголовку пустого списка.
        RECT bounds{};
        if (row >= 0)
            ListView_GetItemRect(list, row, &bounds, LVIR_LABEL);
        else
            GetWindowRect(ListView_GetHeader(list), &bounds);
        if (row >= 0)
        {
            at = {bounds.left + 10, bounds.bottom};
            ClientToScreen(list, &at);
        }
        else
            at = {bounds.left + 10, bounds.bottom};
    }
    else
    {
        // Для проверки попадания нужны клиентские координаты.
        LVHITTESTINFO hit{};
        hit.pt = at;
        ScreenToClient(list, &hit.pt);
        row = ListView_HitTest(list, &hit);
    }
    if (row < 0 || !(ListView_GetItemState(list, row, LVIS_SELECTED) & LVIS_SELECTED))
    {
        ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        if (row >= 0)
            ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    SetFocus(list);
    // Вызывающая сторона владеет меню вплоть до завершения выбора команды.
    auto menu = CreatePopupMenu();
    if (!menu)
        return;
    // Каждая команда получает перевод и явный признак доступности.
    auto append = [&](UINT id, const wchar_t *label, bool enabled) {
        AppendMenuW(menu, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), id, options.text(label).c_str());
    };
    // Групповые команды используют весь выбор, даже если фокус стоит на одной строке.
    const int selected = ListView_GetSelectedCount(list);
    if (selected)
    {
        const bool file = row >= 0 && size_t(row) < rows.size() && !rows[row].folder;
        append(ID_FILE, file ? L"QuickView" : L"OpenItem", selected == 1);
        if (file && allowExternal) append(ID_EXTERNAL, L"ExternalOpen", selected == 1);
        if (selected == 1 && GetWindowTextLengthW(GetDlgItem(window, ID_SEARCH)))
            append(ID_LOCATE, L"LocateResult", true);
        append(ID_EXTRACT_SELECTED, L"ExtractSelected", IsWindowEnabled(GetDlgItem(window, ID_EXTRACT)));
        if (IsDlgButtonChecked(window, ID_BATCH) == BST_CHECKED) {
            append(ID_REPLACE_ENTRY, L"ReplaceEntry", selected == 1 && IsWindowEnabled(GetDlgItem(window, ID_BATCH)));
            append(ID_QUEUE_EDIT, L"QueueEdit", selected == 1 && IsWindowEnabled(GetDlgItem(window, ID_BATCH)));
        } else append(ID_SAVE, L"Save", selected == 1 && IsWindowEnabled(GetDlgItem(window, ID_SAVE)));
        append(ID_RENAME, L"RenameEntry", selected == 1 && IsWindowEnabled(GetDlgItem(window, ID_ADD)));
        append(ID_DELETE, L"RemoveEntries", IsWindowEnabled(GetDlgItem(window, ID_DELETE)));
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    append(ID_ADD, L"AddFiles", IsWindowEnabled(GetDlgItem(window, ID_ADD)));
    if (IsDlgButtonChecked(window, ID_BATCH) == BST_CHECKED) append(ID_REVIEW, L"ReviewChanges", IsWindowEnabled(GetDlgItem(window, ID_SAVE)));
    append(ID_SELECT_ALL, L"SelectAll", ListView_GetItemCount(list) > 0);
    if (!selected)
        append(ID_TEST, L"TestArchive", true);
    // Ноль означает закрытие меню без выбора.
    int command = TrackArchivePopup(window, menu, at, TPM_LEFTALIGN | TPM_TOPALIGN, true);
    DestroyMenu(menu);
    if (command)
        PostMessageW(window, WM_COMMAND, command, 0);
}
