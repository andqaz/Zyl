// Разбирает один запрос для индекса Win32. Текст без маски ищется
// как подстрока, ограничения размера и даты применяются только к файлам.
#pragma once

#include "Desktop.h"
#include <shlwapi.h>
#include <chrono>
#include <algorithm>
#include <string_view>

/// Хранит разобранные условия одного прохода по каталогу архива.
class ArchiveSearch {
    struct Range {
        uint64_t low = 0, high = UINT64_MAX;
        bool active = false;

        bool contains(uint64_t value) const { return low <= value && value <= high; }

        void include(std::wstring_view op, uint64_t value)
        {
            active = true;
            if ((op == L"<" && !value) || (op == L">" && value == UINT64_MAX)) {
                low = 1;
                high = 0;
                return;
            }
            if (op.empty() || op.front() != L'<') low = std::max(low, value + (op == L">"));
            if (op.empty() || op.front() != L'>') high = std::min(high, value - (op == L"<"));
        }
    };

    Range sizes, dates;
    std::wstring pattern;
    bool mask = false, suffix = false;

    static bool number(std::wstring_view text, uint64_t &value)
    {
        value = 0;
        for (auto c : text) {
            if (c < L'0' || c > L'9') return false;
            unsigned digit = c - L'0';
            if (value > (UINT64_MAX - digit) / 10) return false;
            value = value * 10 + digit;
        }
        return !text.empty();
    }

    bool filter(std::wstring_view token)
    {
        bool date = token.starts_with(L"date:");
        if (!date && !token.starts_with(L"size:")) return false;
        token.remove_prefix(5);
        auto pos = token.find_first_of(L"0123456789");
        if (pos == token.npos) return false;
        auto op = token.substr(0, pos);
        if (!op.empty() && op != L"=" && op != L">" && op != L"<" && op != L">=" && op != L"<=") return false;
        token.remove_prefix(pos);
        uint64_t value;
        if (date) {
            uint64_t month, day;
            if (token.size() != 10 || token[4] != L'-' || token[7] != L'-' ||
                !number(token.substr(0,4), value) || !number(token.substr(5,2), month) ||
                !number(token.substr(8), day)) return false;
            using namespace std::chrono;
            if (!year_month_day{year(int(value)), std::chrono::month(unsigned(month)), std::chrono::day(unsigned(day))}.ok()) return false;
            dates.include(op, value * 10000 + month * 100 + day);
        } else {
            auto digits = token.find_first_not_of(L"0123456789");
            if (!number(token.substr(0,digits), value)) return false;
            if (digits != token.npos) {
                std::wstring unit(token.substr(digits));
                uint64_t multiplier = !_wcsicmp(unit.c_str(), L"KB") ? 1024 :
                    !_wcsicmp(unit.c_str(), L"MB") ? 1ull << 20 :
                    !_wcsicmp(unit.c_str(), L"GB") ? 1ull << 30 : 0;
                if (!multiplier || value > UINT64_MAX / multiplier) return false;
                value *= multiplier;
            }
            sizes.include(op, value);
        }
        return true;
    }

public:
    /// Разбирает фильтры один раз. Неизвестные параметры остаются частью имени.
    explicit ArchiveSearch(const std::wstring &query)
    {
        size_t keep = 0;
        for (size_t i = 0; i < query.size();) {
            auto end = query.find(L' ', i);
            if (end == query.npos) end = query.size();
            if (filter(std::wstring_view(query).substr(i, end-i))) {
                pattern.append(query, keep, i - keep);
                keep = std::min(end + 1, query.size());
            }
            i = end + 1;
        }
        pattern.append(query, keep);
        if (sizes.active || dates.active) {
            auto end = pattern.find_last_not_of(L' ');
            pattern.resize(end == pattern.npos ? 0 : end+1);
        }
        mask = pattern.find_first_of(L"*?") != pattern.npos;
        suffix = pattern.starts_with(L'*') && pattern.find_first_of(L"*?;", 1) == pattern.npos;
    }

    /// При фильтрах по свойствам исключает виртуальные папки и неизвестные даты.
    bool matches(const wchar_t *name, const Entry *file = nullptr) const
    {
        if (!file && (sizes.active || dates.active)) return false;
        if (file && (!sizes.contains(file->size) ||
            (dates.active && (!file->modifiedDay || !dates.contains(file->modifiedDay))))) return false;
        if (pattern.empty()) return true;
        if (suffix) {
            const size_t length = pattern.size() - 1, n = wcslen(name);
            return !length || (n >= length && CompareStringOrdinal(name + n - length, -1,
                pattern.c_str() + 1, -1, TRUE) == CSTR_EQUAL);
        }
        if (mask) return PathMatchSpecW(name, pattern.c_str()) != FALSE;
        return FindStringOrdinal(FIND_FROMSTART, name, -1, pattern.c_str(), int(pattern.size()), TRUE) >= 0;
    }
};
