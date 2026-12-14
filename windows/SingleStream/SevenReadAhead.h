// Подготавливает небольшие файлы по соседним индексам плана 7z.
// Порядок запросов определяет SDK. При смене порядка используется обычный поток.
#pragma once
#include "SevenPlan.h"
#include "7zip/IStream.h"
#include <memory>
#include <array>
#include <mutex>

class SevenReadAhead {
  struct Slot {
    const SevenPlan *plan = nullptr;
    size_t index = SIZE_MAX;
    PTP_WORK work = nullptr;
    HANDLE file = INVALID_HANDLE_VALUE;
    std::unique_ptr<BYTE[]> data;
    ~Slot();
    void clear();
  };
  // Не более 6 МиБ данных в очереди даже при медленном чтении.
  static constexpr size_t depth = 48;
  std::array<Slot, depth> slots;
  std::mutex lock;
  size_t previous = SIZE_MAX, next = 0;
  const SevenPlan &plan;
  const bool enabled;
  static void CALLBACK read(PTP_CALLBACK_INSTANCE, void *, PTP_WORK) noexcept;
  void schedule(size_t index);

public:
  // План живёт до завершения всех чтений. Чтение перекрывает ожидание диска даже при двух CPU.
  explicit SevenReadAhead(const SevenPlan &source)
      : plan(source), enabled(source.entries.size() >= 4096) {}
  // Возвращает поток с одной ссылкой или nullptr для синхронного открытия.
  ISequentialInStream *take(size_t index);
};
