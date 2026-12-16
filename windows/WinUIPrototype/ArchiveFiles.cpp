// Команды файлов внутри открытого архива. Буфер привязан к снимку каталога.
// Перенос меняет пути через rn, для копий извлекается только выделение.
// Все изменения публикует обычная транзакция Shell::Change.
#include "Shell.h"
#include "Prompts.h"
#include "Locale.h"
#include "../Desktop/ExtractSelection.h"
#include "../Desktop/Process.h"
#include "../Progress/UpdateInputs.h"
#include <fstream>
#include <unordered_set>
#include <shellapi.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>

namespace
{
std::vector<std::wstring> FileDrop(HWND window)
{
    std::vector<std::wstring> files;
    if (!OpenClipboard(window))
        throw std::system_error(GetLastError(), std::system_category());
    struct Close { ~Close() { CloseClipboard(); } } close;
    auto drop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
    if (!drop)
        return files;
    auto count = DragQueryFileW(drop, UINT_MAX, nullptr, 0);
    for (UINT i = 0; i < count; ++i)
    {
        auto length = DragQueryFileW(drop, i, nullptr, 0);
        std::wstring path(length + 1, 0);
        if (!length || DragQueryFileW(drop, i, path.data(), length + 1) != length)
            throw std::runtime_error("Invalid file list");
        path.resize(length);
        files.push_back(std::move(path));
    }
    return files;
}
}

// При пакетной правке сохраняем рабочие файлы до сохранения или отмены.
// Удаление больших деревьев выполняется вне потока WinUI.
void Shell::ReleaseInputs()
{
    std::erase_if(inputCleanup, [](auto &task) {
        return task.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    });
    std::erase_if(editInputs, [this](const fs::path &path) {
        if (std::any_of(pending.begin(), pending.end(), [&](const auto &change) {
                auto relative = change.source.lexically_relative(path);
                return !relative.empty() && *relative.begin() != L"..";
            }))
            return false;
        inputCleanup.push_back(std::async(std::launch::async, [path] {
            std::error_code error;
            fs::remove_all(path, error);
            if (error)
                OutputDebugStringW(path.c_str());
        }));
        return true;
    });
}

bool Shell::CanPaste() const
{
    return IsClipboardFormatAvailable(CF_HDROP) ||
           (!clipboard.names.empty() && clipboard.archive == archive && clipboard.stamp == session.stamp &&
            clipboard.sequence == GetClipboardSequenceNumber());
}

void Shell::FileAction(std::wstring_view action)
{
    if (!Editable())
        return;
    bool paste = action == L"Paste";
    if (paste && !CanPaste())
        return;
    if (paste && IsClipboardFormatAvailable(CF_HDROP))
    {
        Add(FileDrop(hwnd));
        return;
    }
    bool create = action == L"NewFolder" || action == L"NewFile";
    auto names = paste ? clipboard.names : Selection();
    if (!create && names.empty())
        return;
    if (action == L"Cut" || action == L"Copy")
    {
        using namespace winrt::Windows::ApplicationModel::DataTransfer;
        DataPackage data;
        data.SetData(L"Zyl.ArchiveSelection", winrt::box_value(hstring(L"1")));
        Clipboard::SetContent(data);
        clipboard = {archive, session.stamp, std::move(names), GetClipboardSequenceNumber(), action == L"Cut"};
        return;
    }
    std::unordered_set<std::wstring> taken;
    for (auto &entry : catalog->entries)
    {
        auto path = fs::path(entry.name).generic_wstring();
        if (path.starts_with(folder))
            taken.insert(path.substr(0, path.find(L'/', folder.size())));
    }
    for (auto &change : pending)
        taken.insert(change.renameTo.empty() ? change.member : change.renameTo);
    auto workspace = [&] {
        editInputs.push_back(Workspace(fs::temp_directory_path()));
        return editInputs.back();
    };
    if (create)
    {
        bool directory = action == L"NewFolder";
        std::wstring title = Tr(directory ? L"Новая папка" : L"Новый файл");
        auto leaf = AskName(root, options, directory ? title : title + L".txt", title);
        if (leaf.empty())
            return;
        if (taken.contains(folder + leaf))
            throw std::runtime_error(Utf8(options.text(L"Exists") + L": " + leaf));
        auto source = workspace() / L"item";
        if (directory)
            fs::create_directory(source);
        else if (!std::ofstream(source, std::ios::binary))
            throw std::runtime_error(Utf8(options.text(L"Error")));
        Change({{folder + leaf, source, false}});
        return;
    }
    bool move = paste && clipboard.move;
    std::vector<PendingChange> changes;
    std::vector<std::wstring> sources;
    for (const auto &value : names)
    {
        auto from = MemberPath(value);
        fs::path leaf = fs::path(from).filename();
        auto target = folder + leaf.wstring();
        if (move && target == from)
            continue;
        if (folder.starts_with(from + L"/"))
            throw std::runtime_error(Utf8(options.text(L"Invalid")));
        for (unsigned i = 2; taken.contains(target); ++i)
            target = folder + leaf.stem().wstring() + L" (" + std::to_wstring(i) + L")" + leaf.extension().wstring();
        taken.insert(target);
        sources.push_back(from);
        if (move)
            changes.push_back({from, {}, false, target});
        else
            changes.push_back({target, {}, false});
    }
    if (changes.empty())
        return;
    if (!move)
    {
        auto dir = workspace();
        auto op = PlanSelection(options, session, catalog->entries, L"", sources, dir);
        op->selected.clear();
        if (!Progress(*op))
            return;
        for (size_t i = 0; i < sources.size(); ++i)
            changes[i].source = dir / sources[i];
    }
    Change(std::move(changes));
    if (move)
        clipboard = {};
}
