// Группирует соседние записи одного типа для solid-сжатия LZMA2.
// SDK получает перестановку индексов, а канал читает исходный поток по порядку.
#pragma once
#include "SevenPlan.h"
#include <algorithm>
#include <string_view>

class SevenGroups {
  struct Member {
    DWORD source, first, end;
  };
  std::vector<Member> members;

  static std::wstring_view extension(const std::wstring &name) {
    const auto pos = name.find_last_of(L".\\/");
    if (pos == std::wstring::npos || name[pos] != L'.')
      return {};
    return std::wstring_view(name).substr(pos + 1);
  }

public:
  static constexpr DWORD maxCount = 256;
  // Одна группа ограничена двумя МиБ. Пустые записи SDK выдаёт отдельно.
  explicit SevenGroups(const SevenPlan &plan, bool enabled) {
    if (!enabled)
      return;
    constexpr size_t budget = 2u << 20;
    const auto &items = plan.entries;
    members.resize(items.size());
    for (DWORD first = 0; first < items.size();) {
      DWORD end = first;
      size_t total = 0;
      while (end < items.size() && end - first < maxCount) {
        const auto size = items[end].size;
        if (!size || size > budget - total)
          break;
        total += size_t(size);
        ++end;
      }
      if (end == first)
        ++end;
      for (DWORD i = first; i < end; ++i)
        members[i] = {i, first, end};
      if (end - first > 1) {
        std::stable_sort(members.begin() + first, members.begin() + end,
                         [&](const Member &a, const Member &b) {
                           return extension(items[a.source].name) <
                                  extension(items[b.source].name);
                         });
      }
      first = end;
    }
  }
  // Один и тот же индекс применяется к заголовку и содержимому.
  DWORD source(DWORD index) const {
    return members.empty() ? index : members[index].source;
  }
  bool enabled() const { return !members.empty(); }
  DWORD begin(DWORD index) const { return members[index].first; }
  DWORD end(DWORD index) const { return members[index].end; }
};
