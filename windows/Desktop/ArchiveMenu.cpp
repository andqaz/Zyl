// Формирует системное меню списка по месту вызова и передаёт действия существующим командам просмотрщика.
#include "ArchiveTools.h"
#include "PopupTheme.h"

void ShowArchiveMenu(HWND window, POINT at, const Options &options)
{
    HWND list = GetDlgItem(window, ID_LIST);
    int row;
    if (at.x == -1 && at.y == -1)
    {
        row = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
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
    auto menu = CreatePopupMenu();
    if (!menu)
        return;
    auto append = [&](UINT id, const wchar_t *label, bool enabled) {
        AppendMenuW(menu, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), id, options.text(label).c_str());
    };
    const int selected = ListView_GetSelectedCount(list);
    if (selected)
    {
        append(ID_FILE, L"OpenItem", selected == 1);
        append(ID_EXTRACT_SELECTED, L"ExtractSelected", IsWindowEnabled(GetDlgItem(window, ID_ADD)));
        append(ID_SAVE, L"Save", selected == 1 && IsWindowEnabled(GetDlgItem(window, ID_SAVE)));
        append(ID_DELETE, L"RemoveEntries", IsWindowEnabled(GetDlgItem(window, ID_DELETE)));
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    append(ID_ADD, L"AddFiles", IsWindowEnabled(GetDlgItem(window, ID_ADD)));
    append(ID_SELECT_ALL, L"SelectAll", ListView_GetItemCount(list) > 0);
    if (!selected)
        append(ID_TEST, L"TestArchive", true);
    int command = TrackArchivePopup(window, menu, at);
    DestroyMenu(menu);
    if (command == ID_SELECT_ALL)
    {
        ListView_SetItemState(list, -1, LVIS_SELECTED, LVIS_SELECTED);
    }
    else if (command)
        PostMessageW(window, WM_COMMAND, command, 0);
}
