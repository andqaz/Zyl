// Проверяет хранение последовательных позиций и переход на разрозненный индекс.
// Использует тот же ArchiveIndex, что и виртуальный список WinUI и старое окно.
#include "../Desktop/ArchiveIndex.h"
#include <cassert>

int main()
{
    std::vector<Entry> entries{{L"a/10.txt", 10}, {L"a/2.txt", 2},  {L"b/1.txt", 1}, {L"a/2.txt", 3},
                               {L"b/2.txt", 4},   {L"c/", 0, true}, {L"d/1.txt", 5}, {L"d/2.txt", 6}};
    ArchiveIndex index(entries);
    auto root = index.rows(entries, L"", L"", 0, false);
    assert(root.size() == 4);
    auto a = index.rows(entries, L"a/", L"", 0, false);
    assert(a.size() == 3 && a[0].size == 2 && a[1].size == 3 && a[2].size == 10);
    auto b = index.rows(entries, L"b/", L"", 0, true);
    assert(b.size() == 2 && b[0].size == 4 && b[1].size == 1);
    auto d = index.rows(entries, L"d/", L"", 0, false);
    assert(d.size() == 2 && d[0].size == 5 && d[1].size == 6);
    auto filtered = index.rows(entries, L"", L"*.txt", 0, false);
    assert(filtered.size() == 7);
    FolderOrder cache;
    auto cached = index.rows(entries, L"a/", L"", 0, false, {}, &cache);
    auto reversed = index.rows(entries, L"a/", L"", 0, true, {}, &cache);
    assert(cached[0].size == 2 && reversed[0].size == 10 && reversed[1].size == 2 && reversed[2].size == 3);
    auto moved = std::move(root);
    assert(moved.at(0).folder && moved.at(0).name == L"a" && moved.at(3).name == L"d");
    auto mixed = index.rows(entries, L"", L"*", 2, false);
    assert(mixed.size() == 11 && mixed[0].folder && !mixed[4].folder && mixed.at(10).size == 10);
    std::stop_source cancelled;
    cancelled.request_stop();
    assert(index.rows(entries, L"a/", L"", 0, false, cancelled.get_token()).empty());
}
