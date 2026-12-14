// Читает соседние мелкие записи из канала ядра одним запросом для SDK 7z.
// Один пакет принадлежит операции. Порядок выдачи и границы потоков задаёт SDK.
#pragma once
#include "SevenGroups.h"
#include <array>
#include <cstdio>
#include <memory>
#include <mutex>
#include <stdexcept>

class SevenInput {
  static constexpr size_t maxCount = 32;
  static constexpr size_t maxBytes = 128u << 10;
  const SevenPlan &plan;
  SevenGroups groups;
  std::array<size_t, SevenGroups::maxCount> offsets{};
  std::shared_ptr<std::vector<BYTE>> bytes;
  size_t first = 0, end = 0, queued = 0, high = 0;
  std::mutex mutex;
  bool streaming = false;

  // Нижние 17 бит адресуют до 131072 записей. Старшие содержат длину минус
  // один.
  static void request(DWORD i, DWORD count) {
    const DWORD frame = (i | ((count - 1) << 17)) ^ 0x5a790000u;
    DWORD sent{};
    if (!WriteFile(GetStdHandle(STD_ERROR_HANDLE), &frame, sizeof(frame), &sent,
                   nullptr) ||
        sent != sizeof(frame))
      throw std::runtime_error("7z request");
  }

public:
  explicit SevenInput(const SevenPlan &source, bool grouped)
      : plan(source), groups(source, grouped) {}
  DWORD source(DWORD index) const { return groups.source(index); }
  // Пустой результат означает потоковую передачу большой записи или
  // произвольный доступ.
  std::shared_ptr<std::vector<BYTE>> take(DWORD i, size_t &offset) {
    std::lock_guard<std::mutex> guard(mutex);
    if (!plan.sequential || streaming)
      return {};
    if (groups.enabled() && !queued) {
      if (groups.end(i) - groups.begin(i) == 1)
        return {};
      first = groups.begin(i);
      end = groups.end(i);
      queued = end - first;
      size_t total = 0;
      for (size_t j = first; j < end; ++j) {
        offsets[j - first] = total;
        total += size_t(plan.entries[j].size);
      }
      // Завершённые потоки SDK могут ещё владеть предыдущим блоком.
      if (bytes.use_count() != 1)
        bytes = std::make_shared<std::vector<BYTE>>();
      bytes->resize(total);
      for (size_t j = first; j < end; j += maxCount) {
        const size_t stop = (std::min)(end, j + maxCount);
        const size_t start = offsets[j - first];
        const size_t count =
            (stop == end ? total : offsets[stop - first]) - start;
        request(DWORD(j), DWORD(stop - j));
        if (fread(bytes->data() + start, 1, count, stdin) != count)
          throw std::runtime_error("Incomplete 7z group");
      }
    }
    if (!groups.enabled() && !queued && i >= high) {
      size_t n = 0, total = 0;
      while (n < maxCount && i + n < plan.entries.size()) {
        const auto size = plan.entries[i + n].size;
        if (!size || size > maxBytes - total)
          break;
        offsets[n++] = total;
        total += size_t(size);
      }
      if (n > 1) {
        first = i;
        end = i + n;
        queued = n;
        bytes = std::make_shared<std::vector<BYTE>>(total);
        request(i, DWORD(n));
        if (fread(bytes->data(), 1, total, stdin) != total)
          throw std::runtime_error("Incomplete 7z batch");
        high = end;
      }
    }
    if (queued && i >= first && i < end) {
      auto &pos = offsets[i - first];
      if (pos == SIZE_MAX)
        throw std::runtime_error("Repeated 7z member");
      offset = pos;
      pos = SIZE_MAX;
      --queued;
      return bytes;
    }
    if (i >= high)
      high = i + 1;
    return {};
  }

  // Единственный незавершённый поток удерживает канал до последнего байта.
  bool read(DWORD i, void *out, DWORD count, bool begin, bool last) {
    std::lock_guard<std::mutex> guard(mutex);
    if (begin) {
      if (streaming)
        return false;
      request(i, 1);
      streaming = true;
    }
    if (!streaming || fread(out, 1, count, stdin) != count)
      return false;
    if (last)
      streaming = false;
    return true;
  }
};
