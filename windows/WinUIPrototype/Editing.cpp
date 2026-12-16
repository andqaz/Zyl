// Редактирование ZIP и 7z через общую очередь Zyl. При закрытии учитывает
// изменённые внешним редактором копии, не удаляя несохранённые данные.
#include "../Desktop/ArchiveDrop.h"
#include "../Desktop/PendingChanges.h"
#include "Locale.h"
#include "Prompts.h"
#include "Shell.h"
#include <shellapi.h>

bool Shell::Editable() const
{
    const auto ext = archive.extension().wstring();
    return !loading && parents.empty() && catalog &&
           (!_wcsicmp(ext.c_str(), L".zip") || !_wcsicmp(ext.c_str(), L".7z"));
}

void Shell::ClearEdits()
{
    for (auto &[name, edit] : edits)
    {
        try
        {
            Release(edit);
        }
        catch (const std::exception &)
        {
            OutputDebugStringW(edit.file.c_str());
        }
    }
    edits.clear();
}

bool Shell::CanLeave()
{
    try
    {
        bool changed = !pending.empty();
        for (auto &[name, edit] : edits)
            changed |= EntryModified(edit);
        if (changed)
        {
            auto choice = AskUser(root, L"Zyl", PromptText(options.text(L"SaveOnClose")), options.text(L"ToolSave"),
                                  options.text(L"DiscardEdits"));
            if (choice == controls::ContentDialogResult::Primary)
            {
                Commit();
                return false;
            }
            if (choice != controls::ContentDialogResult::Secondary)
                return false;
        }
        pending.clear();
        ClearEdits();
        return true;
    }
    catch (const std::exception &e)
    {
        Dialog(Tr(L"Ошибка"), Wide(e.what()));
        return false;
    }
}

void Shell::Change(std::vector<PendingChange> changes)
{
    if (!Editable() || changes.empty())
        return;
    auto next = pending;
    for (auto &change : changes)
        QueueChange(next, std::move(change), options);
    pending = std::move(next);
    UpdateActions();
    if (!batch)
        Commit();
}

void Shell::Commit()
{
    if (!Editable())
        return;
    Operation job;
    job.options = options;
    job.source = session.archive;
    job.password = session.password;
    job.change = Operation::Change::Batch;
    job.archiveSize = session.size;
    job.archiveStamp = session.stamp;
    job.batch = pending;
    for (auto &[name, edit] : edits)
    {
        if (!EntryModified(edit))
            continue;
        auto path = fs::path(name).generic_wstring();
        if (std::any_of(job.batch.begin(), job.batch.end(),
                        [&](auto &c) { return c.member == path || path.starts_with(c.member + L"/"); }))
            continue;
        QueueChange(job.batch, {path, edit.file, true}, options);
    }
    if (job.batch.empty())
    {
        Dialog(Tr(L"Сохранение"), options.text(L"NoChange"));
        return;
    }
    // Рабочий поток отпускает защиту только перед ReplaceFileW.
    auto &lock = *archiveLocks.back();
    std::swap(job.sourceGuard.value, lock.value);
    bool saved = false;
    std::exception_ptr failure;
    try
    {
        saved = Progress(job);
    }
    catch (...)
    {
        failure = std::current_exception();
    }
    std::swap(job.sourceGuard.value, lock.value);
    if (!lock.value)
        lock.value = CreateFileW(archive.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock.value == INVALID_HANDLE_VALUE)
    {
        catalog.reset();
        visible.reset();
        list.ItemsSource(nullptr);
        Dialog(Tr(L"Ошибка"), Tr(L"Расположение больше недоступно."));
        Browse(directory);
        return;
    }
    if (failure)
        std::rethrow_exception(failure);
    if (!saved)
        return;
    // Разрешаем многократную вставку после добавления копий. Удаление,
    // замена или перемещение исходных записей сбрасывают старое выделение.
    if (clipboard.archive == archive && clipboard.stamp == session.stamp)
    {
        if (std::any_of(job.batch.begin(), job.batch.end(), [](const auto &item) {
                return item.source.empty() || item.replace;
            }))
            clipboard = {};
        else
        {
            std::error_code error;
            clipboard.stamp = fs::last_write_time(archive, error);
            if (error)
                clipboard = {};
        }
    }
    pending.clear();
    ClearEdits();
    Open(archive, job.password, session.codePage, {}, folder);
}

void Shell::Add(const std::vector<std::wstring> &paths)
{
    if (!Editable())
        return;
    std::vector<PendingChange> changes;
    for (auto &path : paths)
    {
        if (fs::equivalent(path, archive))
            throw std::runtime_error(Utf8(options.text(L"ArchiveDestinationConflict")));
        auto member = folder + fs::path(path).filename().wstring();
        bool exists = std::any_of(catalog->entries.begin(), catalog->entries.end(),
                                  [&](auto &e) { return e.name == member && !e.folder; });
        if (exists && !ConfirmAction(root, options.text(L"ConflictCaption"), member, options.text(L"ConflictReplace")))
            continue;
        changes.push_back({member, path, exists});
    }
    Change(std::move(changes));
}

void Shell::ShowExternal()
{
    if (!parents.empty() || list.SelectedItems().Size() != 1)
        return;
    auto e = visible->rows.at(list.SelectedIndex());
    if (e.folder)
        return;
    if (std::count_if(catalog->entries.begin(), catalog->entries.end(), [&](auto &v) { return v.name == e.name; }) != 1)
        throw std::runtime_error(Utf8(options.text(L"Invalid")));
    if (e.encrypted && session.password.empty() && !Password())
        return;
    auto it = edits.find(e.name);
    if (it == edits.end())
    {
        Session edit = session;
        edit.codePage = e.codePage;
        PrepareEntry(hwnd, options, edit, e);
        it = edits.emplace(e.name, std::move(edit)).first;
    }
    auto &file = it->second.file;
    if ((INT_PTR)ShellExecuteW(hwnd, L"open", file.c_str(), nullptr, file.parent_path().c_str(), SW_SHOWNORMAL) <= 32)
        throw std::runtime_error(Utf8(file.wstring()));
    UpdateActions();
}

void Shell::Edit(std::wstring_view action)
{
    if (!Editable())
        return;
    if (action == L"Add")
    {
        Add(PickInputs(hwnd, options.text(L"UseSelection").c_str()));
        return;
    }
    if (action == L"Save")
    {
        Commit();
        return;
    }
    if (action == L"Batch")
    {
        if (batch && !pending.empty() &&
            !ConfirmAction(root, L"Zyl", options.text(L"DiscardBatch"), options.text(L"DiscardEdits")))
            return;
        pending.clear();
        batch = !batch;
        UpdateActions();
        return;
    }
    if (action == L"Review")
    {
        std::wstring text;
        for (const auto &change : pending)
        {
            text += options.text(!change.renameTo.empty() ? L"RenameEntry"
                                 : change.source.empty()  ? L"ToolDelete"
                                 : change.replace         ? L"ConflictReplace"
                                                          : L"ToolAdd") +
                    L"   " + change.member;
            if (!change.renameTo.empty())
                text += L" → " + change.renameTo;
            if (!change.source.empty())
                text += L" ← " + change.source.wstring();
            text += L"\n";
        }
        Dialog(options.text(L"ReviewChanges"), text);
        return;
    }
    if (action == L"Undo")
    {
        if (!pending.empty())
            pending.pop_back();
        UpdateActions();
        return;
    }
    auto names = Selection();
    if (names.empty())
        return;
    if (action == L"Remove")
    {
        auto question = options.text(L"ConfirmRemove") + L" (" + std::to_wstring(names.size()) + L")";
        for (size_t i = 0; i < std::min<size_t>(names.size(), 5); ++i)
            question += L"\n" + names[i];
        if (!ConfirmAction(root, L"Zyl", question, options.text(L"ToolDelete")))
            return;
        std::vector<PendingChange> changes;
        for (auto &n : names)
            changes.push_back({n, {}, false});
        Change(std::move(changes));
    }
    else if (names.size() == 1 && action == L"Rename")
    {
        fs::path from(names.front());
        auto leaf = AskName(root, options, from.filename().wstring());
        if (!leaf.empty() && leaf != from.filename())
            Change({{from.generic_wstring(), {}, false, (from.parent_path() / leaf).generic_wstring()}});
    }
    else if (names.size() == 1 && action == L"Replace" && !visible->rows.at(list.SelectedIndex()).folder)
    {
        auto path = Pick(hwnd, false, false);
        if (!path.empty() && !fs::equivalent(path, archive))
            Change({{names.front(), path, true}});
    }
}
