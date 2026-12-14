// Передаёт прогресс упаковки в Zyl.Progress по мере обработки входа.
// Завершающие 100 процентов отправляет только код публикации результата.
#pragma once
#include <cstdio>
#include <mutex>

class PackProgress {
  const unsigned long long total;
  std::mutex lock;
  int previous = -1;

public:
  PackProgress(bool enabled, unsigned long long bytes)
      : total(enabled ? bytes : 0) {}
  // Обработчики SDK могут передавать повторные значения из разных потоков.
  void update(unsigned long long completed) noexcept {
    if (!total)
      return;
    const int percent =
        completed >= total ? 99 : int(100.0 * completed / total);
    std::lock_guard<std::mutex> guard(lock);
    if (percent > previous) {
      previous = percent;
      printf("PROGRESS %d\n", percent);
      fflush(stdout);
    }
  }
};
