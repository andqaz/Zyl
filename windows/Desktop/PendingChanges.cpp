// Очередь хранит архивные имена и ссылки на входные файлы до запуска рабочего задания.
#include "PendingChanges.h"
#include "../Progress/UpdateInputs.h"
#include <algorithm>

void QueueChange(std::vector<PendingChange> &queue, PendingChange item, const Options &o)
{
    item.member = MemberPath(item.member);
    for (auto it = queue.begin(); it != queue.end();)
    {
        if (it->member == item.member) {
            *it = std::move(item);
            return;
        }
        const bool ancestor = item.member.starts_with(it->member + L"/");
        const bool descendant = it->member.starts_with(item.member + L"/");
        if (ancestor || descendant) {
            if (item.source.empty() && it->source.empty() && item.renameTo.empty() && it->renameTo.empty()) {
                if (ancestor) return;
                it = queue.erase(it);
                continue;
            }
            throw std::runtime_error(Utf8(o.text(L"BatchOverlap") + L": " + it->member));
        }
        ++it;
    }
    queue.push_back(std::move(item));
}

void ReviewChanges(HWND w, const std::vector<PendingChange> &queue, const Options &o)
{
    std::wstring text;
    for (const auto &item : queue) {
        text += o.text(!item.renameTo.empty() ? L"RenameEntry" : item.source.empty() ? L"ToolDelete" : item.replace ? L"ConflictReplace" : L"ToolAdd");
        text += L"   " + item.member;
        if (!item.renameTo.empty()) text += L" → " + item.renameTo;
        if (!item.source.empty()) text += L"   ←   " + item.source.wstring();
        text += L"\n";
    }
    MessageBoxW(w, text.c_str(), o.text(L"ReviewChanges").c_str(), MB_OK);
}

bool DiscardChanges(HWND w, const std::vector<PendingChange> &queue, const Options &o)
{
    return queue.empty() || MessageBoxW(w, o.text(L"DiscardBatch").c_str(), L"Zyl",
                                         MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES;
}
