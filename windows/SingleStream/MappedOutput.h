// Окно записи во временный файл Windows. Представление живёт не дольше одного
// участка вывода декодера. Незаполненный хвост удаляется перед публикацией.
#pragma once
#include "../Cabinet/Output.h"
#include <algorithm>
#include <cstdint>
#include <limits>
class MappedOutput {
  HANDLE file;
  CabHandle mapping;
  unsigned char *view = nullptr;
  uint64_t capacity = 0, base = 0;
  size_t length = 0;
  const size_t span;
  void unmap() {
    if (view) {
      if (!UnmapViewOfFile(view))
        CabinetError("Unmap output");
      view = nullptr;
    }
  }

public:
  explicit MappedOutput(HANDLE f, size_t windowSize = 128 << 10)
      : file(f), span(windowSize) {}
  ~MappedOutput() {
    if (view)
      UnmapViewOfFile(view);
  }
  MappedOutput(const MappedOutput &) = delete;
  // При известном размере объекты отображения можно совместно использовать
  // между декодерами; каждому потоку принадлежит собственное представление.
  void reserve(uint64_t n) {
    if (n <= capacity)
      return;
    unmap();
    mapping = CabHandle();
    HANDLE h = CreateFileMappingW(file, nullptr, PAGE_READWRITE, DWORD(n >> 32),
                                  DWORD(n), nullptr);
    if (!h)
      CabinetError("Map stream output");
    mapping = CabHandle(h);
    capacity = n;
  }
  unsigned char *window(uint64_t pos, size_t &n) {

    const auto start = pos & ~uint64_t(span - 1);
    if (!view || start != base || pos >= base + length) {
      unmap();
      if (pos >= capacity)
        reserve(start + (1 << 20));
      base = start;
      length = size_t(std::min<uint64_t>(span, capacity - base));
      view = static_cast<unsigned char *>(
          MapViewOfFile(mapping.value, FILE_MAP_WRITE, DWORD(base >> 32),
                        DWORD(base), length));
      if (!view)
        CabinetError("Map output window");
    }
    const size_t offset = size_t(pos - base);
    n = std::min(n, length - offset);
    return view + offset;
  }
  void finish(uint64_t actual) {
    unmap();
    mapping = CabHandle();
    FILE_END_OF_FILE_INFO eof{};
    eof.EndOfFile.QuadPart = actual;
    if (!SetFileInformationByHandle(file, FileEndOfFileInfo, &eof, sizeof(eof)))
      CabinetError("Finish stream output");
  }
};
