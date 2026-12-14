// Строит представление папки для виртуального ListView. Папки без явной
// записи выводятся из путей, типы Shell вычисляются до сортировки.
#include "ArchiveIndex.h"
#include "ArchiveSearch.h"
#include "ArchiveTools.h"
#include <algorithm>
#include <set>
#include <numeric>
#include <thread>
#include <shlwapi.h>

namespace {
// Сортируем непересекающиеся части массива ссылок. На слабых ПК и коротких
// списках оставляем один поток. Слияние сохраняет порядок дубликатов.
template<class Iterator, class Compare>
void SortRange(Iterator first, Iterator last, Compare compare, unsigned workers)
{
    constexpr size_t minChunk = 32768;
    if (workers < 2 || size_t(last - first) < 2 * minChunk) {
        std::stable_sort(first, last, compare);
        return;
    }
    auto middle = first + (last - first) / 2;
    auto left = std::async(std::launch::async | std::launch::deferred, [=] {
        SortRange(first, middle, compare, workers / 2);
    });
    SortRange(middle, last, compare, workers - workers / 2);
    left.get();
    std::inplace_merge(first, middle, last, compare);
}
}

void ArchiveIndex::Directory::append(size_t index)
{
    if (!count) first = index;
    if (positions.empty() && index != first + count) {
        positions.resize(count);
        std::iota(positions.begin(), positions.end(), static_cast<uint32_t>(first));
    }
    if (!positions.empty()) positions.push_back(static_cast<uint32_t>(index));
    ++count;
}

ArchiveIndex::ArchiveIndex(const std::vector<Entry> &entries, std::stop_token stop)
{
    if (entries.size() > INT_MAX) throw std::length_error("Too many archive entries");
    std::wstring parent;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (stop.stop_requested()) return;
        const auto &e = entries[i];
        const auto end = e.name.find_last_of(L"/\\") + 1;
        parent.assign(e.name, 0, e.folder ? e.name.size() : end);
        std::replace(parent.begin(), parent.end(), L'\\', L'/');
        if (e.folder && !parent.empty() && parent.back() != L'/') parent += L'/';
        auto &group = folders[parent];
        if (e.folder) group.modifiedDay = e.modifiedDay;
        if (!e.folder && end < e.name.size()) group.append(i);
    }
}

ArchiveRows ArchiveIndex::rows(const std::vector<Entry> &entries, const std::wstring &folder,
                               const std::wstring &query, int column, bool descending,
                               std::stop_token stop, FolderOrder *cache) const
{
    const ArchiveSearch search(query);
    ArchiveRows result;
    result.base = entries.data();
    std::set<std::wstring> dirs;
    const bool cached = cache && cache->column == column && cache->path == folder;
    bool nested = false;
    for (auto it = folders.lower_bound(folder); it != folders.end() && it->first.starts_with(folder); ++it) {
        if (stop.stop_requested()) return {};
        const auto &[parent, group] = *it;
        for (size_t start = folder.size(); start < parent.size();) {
            auto end = parent.find(L'/', start);
            if (end > start && (query.empty() || search.matches(parent.substr(start, end - start).c_str())))
                dirs.emplace(parent, folder.size(), end - folder.size());
            if (query.empty()) break;
            start = end + 1;
        }
        if (query.empty() && parent != folder) continue;
        if (cached && parent == folder) continue;
        if (parent != folder && group.count != 0) nested = true;
        if (query.empty()) result.order.reserve(group.count);
        for (size_t i = 0; i < group.count; ++i) {
            const size_t pos = group.positions.empty() ? group.first + i : group.positions[i];
            if (stop.stop_requested()) return {};
            const auto &file = entries[pos];
            if (query.empty() || search.matches(file.name.c_str() + parent.size(), &file))
                result.order.push_back(static_cast<int32_t>(pos));
        }
    }
    if (cached) {
        if (query.empty()) result.order.reserve(cache->files.size());
        for (auto file : cache->files) {
            if (stop.stop_requested()) return {};
            if (query.empty() || search.matches(entries[file].name.c_str() + folder.size(), &entries[file]))
                result.order.push_back(file);
        }
    }
    const auto fileCount = result.order.size();
    if (dirs.size() > INT_MAX - fileCount) throw std::length_error("Too many visible rows");
    result.directories.reserve(dirs.size());
    for (const auto &dir : dirs) {
        if (stop.stop_requested()) return {};
        result.directories.push_back({dir, 0, true, false});
        if (auto node = folders.find(folder + dir + L"/"); node != folders.end())
            result.directories.back().modifiedDay = node->second.modifiedDay;
        result.order.push_back(-static_cast<int32_t>(result.directories.size()));
    }

    // stable_sort не поддерживает stop_token. При отмене частичный порядок
    // остаётся внутри задачи и никогда не попадает в виртуальный список.
    struct Cancelled {};
    auto compare = [&](int32_t left, int32_t right, int typeOrder = 0) {
        const auto *x = &result.resolve(left);
        const auto *y = &result.resolve(right);
        if (stop.stop_requested()) throw Cancelled{};
        if (x->folder != y->folder) return x->folder;
        int cmp = typeOrder;
        if (column == 2) cmp = x->size < y->size ? -1 : x->size > y->size;
        if (!cmp) cmp = StrCmpLogicalW(x->name.c_str(), y->name.c_str());
        return descending ? cmp > 0 : cmp < 0;
    };
    auto &order = result.order;
    try {
        if (cached && !nested && (cache->descending == descending || column != 1)) {
            auto foldersBegin = order.begin() + fileCount;
            if (cache->descending != descending) {
                // Обращаем только порядок групп. Равные имена сохраняют порядок в архиве.
                std::reverse(order.begin(), foldersBegin);
                for (auto group = order.begin(); group != foldersBegin;) {
                    auto end = group + 1;
                    while (end != foldersBegin && !compare(*group, *end)) ++end;
                    std::reverse(group, end);
                    group = end;
                }
            }
            std::stable_sort(foldersBegin, order.end(), compare);
            std::rotate(order.begin(), foldersBegin, order.end());
        } else if (column != 1) {
            const unsigned workers = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u);
            // Архиваторы часто записывают файлы в уже отсортированном порядке.
            if (!std::is_sorted(order.begin(), order.end(), compare))
                SortRange(order.begin(), order.end(), compare, workers);
        } else {
            struct Key { int32_t entry; const std::wstring *type; };
            std::vector<Key> keys;
            keys.reserve(order.size());
            for (auto file : order) {
                if (stop.stop_requested()) return {};
                keys.push_back({file, file < 0 ? nullptr : &FileAppearance(result.resolve(file)).type});
            }
            std::stable_sort(keys.begin(), keys.end(), [&](Key a, Key b) {
                int cmp = 0;
                if (a.type && b.type && a.type != b.type)
                    cmp = CompareStringOrdinal(a.type->c_str(), -1, b.type->c_str(), -1, TRUE) - CSTR_EQUAL;
                return compare(a.entry, b.entry, cmp);
            });
            for (size_t i = 0; i < keys.size(); ++i) order[i] = keys[i].entry;
        }
        if (cache && query.empty() && (!cached || cache->descending != descending)) {
            FolderOrder updated{folder, {}, column, descending};
            updated.files.assign(order.end() - fileCount, order.end());
            *cache = std::move(updated);
        }
    } catch (Cancelled &) { return {}; }
    return result;
}
