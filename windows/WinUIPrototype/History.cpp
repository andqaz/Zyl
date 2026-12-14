// История переходов одного окна WinUI. Позиция меняется только после
// успешного чтения каталога. Поиск и сортировка не создают новых адресов.
#include "Locale.h"
#include "Shell.h"

void Shell::BindHistory()
{
    item<controls::Button>(L"HistoryBack").Click([this](auto &&, auto &&) { Travel(-1); });
    item<controls::Button>(L"HistoryForward").Click([this](auto &&, auto &&) { Travel(1); });
}

void Shell::UpdateHistory()
{
    const bool enabled = !loading && !destination && !composer && !packing;
    item<controls::Button>(L"HistoryBack").IsEnabled(enabled && current > 0);
    item<controls::Button>(L"HistoryForward").IsEnabled(enabled && current + 1 < history.size());
}

void Shell::RecordLocation()
{
    Location entry{Disk() ? directory : archive, parents, folder, Disk(), session.codePage, outerStamp};
    if (destination)
    {
        current = *destination;
        destination.reset();
        history[current] = std::move(entry);
        UpdateHistory();
        return;
    }
    if (!history.empty())
    {
        auto &old = history[current];
        if (old.disk == entry.disk && old.path == entry.path && old.prefix == entry.prefix && old.chain == entry.chain)
        {
            old = std::move(entry);
            UpdateHistory();
            return;
        }
        history.resize(current + 1);
    }
    constexpr size_t limit = 128;
    if (history.size() >= limit)
        history.erase(history.begin());
    history.push_back(std::move(entry));
    current = history.size() - 1;
    UpdateHistory();
}

void Shell::RejectDestination()
{
    if (destination)
    {
        if (*destination < current)
            --current;
        history.erase(history.begin() + *destination);
        destination.reset();
    }
    UpdateHistory();
}

void Shell::Travel(int direction)
{
    if (busy || loading || packing || reading || popup || composer || inSettings || destination ||
        (direction < 0 ? current == 0 : current + 1 >= history.size()))
        return;
    const size_t index = direction < 0 ? current - 1 : current + 1;
    const auto target = history[index];
    std::error_code ec;
    if (!(target.disk ? fs::is_directory(target.path, ec) : fs::is_regular_file(target.path, ec)) ||
        (!target.chain.empty() && (fs::last_write_time(target.chain.front(), ec) != target.outerStamp || ec)))
    {
        destination = index;
        RejectDestination();
        Dialog(Tr(L"Ошибка"), Tr(L"Расположение больше недоступно."));
        return;
    }
    const bool internal = !target.disk && archive == target.path && parents == target.chain;
    if (!internal && !CanLeave())
        return;
    destination = index;
    UpdateHistory();
    if (internal)
        Navigate(catalog->index.containsFolder(target.prefix) ? target.prefix : L"");
    else if (target.disk)
        Browse(target.path);
    else
        Open(target.path, {}, target.page, target.chain, target.prefix);
}

void Shell::AcceptArchive()
{
    session = std::move(opening->session);
    parents = std::move(opening->chain);
    archiveLocks = std::move(opening->locks);
    outerStamp = opening->outerStamp;
    opening.reset();
    archive = session.archive;
    directory = (parents.empty() ? archive : parents.front()).parent_path();
}
