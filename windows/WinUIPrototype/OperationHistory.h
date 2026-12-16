// Правила истории центра операций. Журнал применяет лимит под мьютексом,
// а WinUI форматирует время запуска в локальном часовом поясе пользователя.
#pragma once
#include "Activity.h"
#include <algorithm>
#include <span>

namespace transfer
{
inline constexpr size_t historyLimit = 25;

/// Возвращает записи от новых к старым и удаляет лишние завершённые записи.
/// Указатели действительны только пока вызывающий код удерживает журнал.
inline std::vector<Snapshot *> Recent(std::span<Snapshot> entries,
                                       void (*discard)(std::wstring_view) = nullptr)
{
    std::vector<Snapshot *> rows;
    rows.reserve(historyLimit + 1);
    size_t active = 0;
    for (auto &row : entries)
    {
        if (row.state == State::Empty)
            continue;
        if (row.Active())
            ++active;
        rows.push_back(&row);
    }
    std::stable_sort(rows.begin(), rows.end(),
                     [](const Snapshot *a, const Snapshot *b) { return a->created > b->created; });
    // Активная запись служит каналом отмены и паузы. Не вытесняем её из-за истории.
    size_t available = active >= historyLimit ? 0 : historyLimit - active;
    std::erase_if(rows, [&](Snapshot *row) {
        if (row->Active())
            return false;
        if (available)
        {
            --available;
            return false;
        }
        if (discard)
            discard(std::wstring_view(row->id, 36));
        *row = {};
        return true;
    });
    return rows;
}

/// Сверяет состояние под блокировкой журнала. Повторный запуск использует тот же ID.
inline void ClearDisplayed(std::span<Snapshot> entries, std::span<const Snapshot> displayed,
                           void (*discard)(std::wstring_view) = nullptr)
{
    for (auto &row : entries)
    {
        if (row.state == State::Empty || row.Active())
            continue;
        const std::wstring_view id(row.id, 36);
        if (std::any_of(displayed.begin(), displayed.end(), [&](const Snapshot &old) {
                return old.state == row.state && old.updated == row.updated && old.created == row.created &&
                       std::wstring_view(old.id, 36) == id;
            }))
        {
            if (discard)
                discard(id);
            row = {};
        }
    }
}

/// Форматирует UTC FILETIME относительно местной даты. При ошибке скрывает метку.
inline std::wstring OperationTime(uint64_t stamp, const SYSTEMTIME &today)
{
    FILETIME file{DWORD(stamp), DWORD(stamp >> 32)};
    SYSTEMTIME utc{}, local{};
    wchar_t clock[80]{}, date[80]{};
    if (!stamp || !FileTimeToSystemTime(&file, &utc) || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local) ||
        !GetTimeFormatEx(nullptr, TIME_NOSECONDS, &local, nullptr, clock, ARRAYSIZE(clock)))
        return {};
    if (local.wYear == today.wYear && local.wMonth == today.wMonth && local.wDay == today.wDay)
        return clock;
    if (!GetDateFormatEx(nullptr, DATE_SHORTDATE, &local, nullptr, date, ARRAYSIZE(date), nullptr))
        return {};
    return std::wstring(date) + L" " + clock;
}
} // namespace transfer
