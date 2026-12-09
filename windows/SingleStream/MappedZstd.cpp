// Распаковывает кадр Zstandard прямо в скользящее представление файла.
// Словарь остаётся доступным при смене представлений без копирования блока.
#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>
#include "../Cabinet/Output.h"
#include <array>
#include <algorithm>
#include <memory>
#include <vector>

namespace {
class FramedInput {
  HANDLE file;
  std::vector<char> bytes;
  size_t start = 0, end = 0;

public:
  explicit FramedInput(HANDLE f) : file(f), bytes(ZSTD_BLOCKSIZE_MAX + 32) {}
  bool peek(size_t n, const char *&ptr) {
    if (n > bytes.size())
      throw std::runtime_error("Invalid Zstandard block size");
    if (end - start < n) {
      memmove(bytes.data(), bytes.data() + start, end - start);
      end -= start;
      start = 0;
      DWORD read;
      if (!ReadFile(file, bytes.data() + end, DWORD(bytes.size() - end), &read,
                    nullptr))
        CabinetError("Read Zstandard block");
      end += read;
    }
    ptr = bytes.data() + start;
    return end - start >= n;
  }
  void consume(size_t n) { start += n; }
};
size_t checked(size_t result) {
  if (ZSTD_isError(result))
    throw std::runtime_error(ZSTD_getErrorName(result));
  return result;
}
// Перед освобождением представления ограничиваем словарь фактическим окном
// кадра. Первый байт хранится отдельно, чтобы явно переустановить обе части
// истории zstd до освобождения прежнего диапазона.
class SlidingHistory {
  static constexpr size_t segment = 1 << 20;
  struct View {
    void *ptr = nullptr;
    uint64_t end = 0;
  };
  // До 1 МиБ словаря, один текущий блок и одно неполное представление.
  std::array<View, 3> views{};
  CabHandle section;
  uintptr_t base = 0;
  uint64_t next = 0, size;
  char oldest = 0;

public:
  explicit SlidingHistory(uint64_t n) : size(n) {}
  ~SlidingHistory() {
    for (auto &v : views)
      if (v.ptr)
        UnmapViewOfFile(v.ptr);
  }
  bool open(HANDLE file) {
    void *region = VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS);
    if (!region)
      return false;
    base = reinterpret_cast<uintptr_t>(region);
    if (!VirtualFree(region, 0, MEM_RELEASE))
      return false;
    HANDLE h = CreateFileMappingW(file, nullptr, PAGE_READWRITE, 0, DWORD(size),
                                  nullptr);
    if (!h)
      return false;
    section = CabHandle(h);
    return true;
  }
  char *window(ZSTD_DCtx *ctx, uint64_t pos, size_t needed, size_t dictionary) {
    while (next < pos + needed) {
      for (auto &v : views) {
        if (!v.ptr || v.end + dictionary > pos)
          continue;
        const char *history = reinterpret_cast<char *>(base + pos - dictionary);
        oldest = *history;
        ZSTD_insertBlock(ctx, &oldest, 1);
        if (dictionary > 1)
          ZSTD_insertBlock(ctx, history + 1, dictionary - 1);
        if (!UnmapViewOfFile(v.ptr))
          CabinetError("Unmap Zstandard history");
        v.ptr = nullptr;
      }
      auto &slot = views[(next / segment) % views.size()];
      if (slot.ptr)
        return nullptr;
      size_t n = size_t(std::min<uint64_t>(segment, size - next));
      slot.ptr = MapViewOfFileEx(section.value, FILE_MAP_WRITE, 0, DWORD(next),
                                 n, reinterpret_cast<void *>(base + next));
      if (!slot.ptr)
        return nullptr;
      next += n;
      slot.end = next;
    }
    return reinterpret_cast<char *>(base + pos);
  }
};
} // namespace
// Один кадр с объявленной длиной и ограниченным словарём. При отказе
// оптимизации вызывающая сторона перематывает оба файла перед повтором.
bool DecodeMappedZstd(HANDLE input, HANDLE output) {
  FramedInput source(input);
  const char *data;
  if (!source.peek(ZSTD_FRAMEHEADERSIZE_MAX, data))
    return false;
  ZSTD_frameHeader frame{};
  if (checked(ZSTD_getFrameHeader(&frame, data, ZSTD_FRAMEHEADERSIZE_MAX)) ||
      frame.frameType != ZSTD_frame || frame.dictID || !frame.windowSize ||
      frame.windowSize > (1u << 20) || !frame.frameContentSize ||
      frame.frameContentSize > (64u << 20))
    return false;
  SlidingHistory dest(frame.frameContentSize);
  if (!dest.open(output))
    return false;
  std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> ctx(ZSTD_createDCtx(),
                                                           ZSTD_freeDCtx);
  if (!ctx)
    throw std::bad_alloc();
  checked(ZSTD_decompressBegin(ctx.get()));
  uint64_t pos = 0;

  while (size_t need = ZSTD_nextSrcSizeToDecompress(ctx.get())) {
    if (!source.peek(need, data))
      throw std::runtime_error("Incomplete Zstandard frame");
    size_t available = size_t(
        std::min<uint64_t>(frame.blockSizeMax, frame.frameContentSize - pos));
    char scratch;
    auto target = available
                      ? dest.window(ctx.get(), pos, available, frame.windowSize)
                      : &scratch;
    if (!target)
      return false;
    pos += checked(
        ZSTD_decompressContinue(ctx.get(), target, available, data, need));
    source.consume(need);
  }
  if (pos != frame.frameContentSize)
    throw std::runtime_error("Zstandard size mismatch");
  return !source.peek(1, data);
}
