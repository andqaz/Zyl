// Ограниченный конвейер чтения для файлового обратного вызова 7z.
// Задания Windows не обращаются к COM и не меняют счётчики прогресса.
#include "SevenReadAhead.h"
#include "Common/MyCom.h"
#include <algorithm>

namespace {
constexpr DWORD maxBytes = 128u << 10;
class MemoryMember final : public ISequentialInStream, public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_1(ISequentialInStream)
  std::unique_ptr<BYTE[]> bytes;
  DWORD offset = 0, size;
  HANDLE file;

public:
  // Удерживаем файл без разрешения записи до освобождения потока кодировщиком.
  MemoryMember(std::unique_ptr<BYTE[]> data, DWORD length, HANDLE handle)
      : bytes(std::move(data)), size(length), file(handle) {}
  ~MemoryMember() { CloseHandle(file); }
  STDMETHOD(Read)(void *p, UInt32 n, UInt32 *done) noexcept override {
    const DWORD count = std::min<DWORD>(size - offset, n);
    if (count)
      memcpy(p, bytes.get() + offset, count);
    offset += count;
    if (done)
      *done = count;
    return S_OK;
  }
};
} // namespace

void SevenReadAhead::Slot::clear() {
  if (work)
    WaitForThreadpoolWorkCallbacks(work, TRUE);
  if (file != INVALID_HANDLE_VALUE)
    CloseHandle(file);
  file = INVALID_HANDLE_VALUE;
  data.reset();
  index = SIZE_MAX;
}

SevenReadAhead::Slot::~Slot() {
  clear();
  if (work)
    CloseThreadpoolWork(work);
}

void CALLBACK SevenReadAhead::read(PTP_CALLBACK_INSTANCE, void *context,
                                   PTP_WORK) noexcept {
  auto &slot = *static_cast<Slot *>(context);
  const auto &item = slot.plan->entries[slot.index];
  try {
    const auto path = slot.plan->root / item.name;
    slot.file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (slot.file == INVALID_HANDLE_VALUE)
      return;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(slot.file, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        info.nFileSizeHigh || info.nFileSizeLow != item.size ||
        CompareFileTime(&info.ftLastWriteTime, &item.modified))
      return;
    std::unique_ptr<BYTE[]> data(new BYTE[info.nFileSizeLow]);
    DWORD got;
    if (ReadFile(slot.file, data.get(), info.nFileSizeLow, &got, nullptr) &&
        got == info.nFileSizeLow)
      slot.data = std::move(data);
  } catch (...) {
    // Ошибку открытия сообщит основной обработчик при запросе именно этой записи.
    slot.data.reset();
  }
}

void SevenReadAhead::schedule(size_t index) {
  if (index >= plan.entries.size())
    return;
  const auto &item = plan.entries[index];
  if (!item.size || item.size > maxBytes ||
      (item.attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE |
                          FILE_ATTRIBUTE_REPARSE_POINT)))
    return;
  auto &slot = slots[index % depth];
  if (slot.index == index)
    return;
  if (slot.index != SIZE_MAX)
    slot.clear();
  if (!slot.work)
    slot.work = CreateThreadpoolWork(read, &slot, nullptr);
  if (!slot.work)
    return;
  slot.plan = &plan;
  slot.index = index;
  SubmitThreadpoolWork(slot.work);
}

ISequentialInStream *SevenReadAhead::take(size_t index) {
  if (!enabled)
    return nullptr;
  std::lock_guard guard(lock);
  auto &slot = slots[index % depth];
  MemoryMember *result = nullptr;
  if (slot.index == index) {
    WaitForThreadpoolWorkCallbacks(slot.work, FALSE);
    if (slot.data) {
      result = new (std::nothrow) MemoryMember(
          std::move(slot.data), DWORD(plan.entries[index].size), slot.file);
      if (result) {
        slot.file = INVALID_HANDLE_VALUE;
        static_cast<ISequentialInStream *>(result)->AddRef();
      }
    }
    slot.clear();
  }
  // После разрыва не читаем целое окно по неподтверждённому прогнозу.
  // Небольшие пропуски (например, пустые файлы) пополняем за один проход.
  if (previous != SIZE_MAX && index > previous &&
      (index == previous + 1 || index < next)) {
    next = std::max(next, index + 1);
    const auto end = index + std::min(depth, plan.entries.size() - index - 1);
    while (next <= end)
      schedule(next++);
  } else {
    next = index + 1;
  }
  previous = index;
  return result;
}
