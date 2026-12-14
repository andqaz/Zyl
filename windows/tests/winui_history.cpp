// Изолированная проверка истории WinUI без доступа к журналу пользователя.
// Проверяет ограничение, хронологию, сохранность активных задач и смену даты.
#include "../WinUIPrototype/OperationHistory.h"
#include <cassert>
#include <iostream>

int main()
{
    using namespace transfer;
    Snapshot entries[40]{};
    for (size_t i = 0; i < 40; ++i)
    {
        entries[i].created = 40 - i;
        entries[i].updated = i + 1;
        entries[i].state = i % 2 ? State::Done : State::Failed;
    }
    std::reverse(std::begin(entries), std::end(entries));
    entries[0].state = State::Paused;
    auto rows = Recent(entries);
    assert(rows.size() == 25 && rows.back() == entries);
    for (size_t i = 0; i < 24; ++i)
        assert(rows[i]->created == 40 - i);
    assert(std::count_if(std::begin(entries), std::end(entries), [](auto &e) { return e.state != State::Empty; }) ==
           25);
    assert(Recent(entries, true).size() == 1 && entries[0].state == State::Paused);
    for (auto &entry : entries)
        entry.state = State::Running;
    assert(Recent(entries, true).size() == 40);
    for (auto &entry : entries)
        entry.state = State::Cancelled;
    assert(Recent(entries).size() == 25 && Recent(entries, true).empty());

    SYSTEMTIME local{2026, 12, 0, 31, 23, 59}, tomorrow{2027, 1, 0, 1}, utc{};
    FILETIME ft{};
    assert(TzSpecificLocalTimeToSystemTime(nullptr, &local, &utc));
    assert(SystemTimeToFileTime(&utc, &ft));
    auto stamp = (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    auto time = OperationTime(stamp, local);
    auto full = OperationTime(stamp, tomorrow);
    assert(!time.empty() && full.size() > time.size() && full.ends_with(time));
    assert(OperationTime(0, local).empty());
    std::wcout << L"History OK: " << time << L" / " << full << std::endl;
}
