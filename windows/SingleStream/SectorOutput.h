// Вывод декодера в локальный файл без промежуточной копии в системном кэше.
// Целые секторы записываются сразу. Хвост дополняется только на время записи,
// после чего логическая длина восстанавливается перед публикацией.
#pragma once
#include "../Cabinet/Output.h"
#include <algorithm>
#include <cstdint>

class SectorOutput {
public:
  static constexpr DWORD alignment = 4096;
  explicit SectorOutput(HANDLE output) : file(output) {}
  SectorOutput(const SectorOutput &) = delete;
  // Принимает произвольно нарезанные данные, включая несогласованные границы
  // кадров.
  void append(const void *data, size_t size) {
    auto p = static_cast<const unsigned char *>(data);
    while (size) {
      if (!used && !(reinterpret_cast<uintptr_t>(p) % alignment) &&
          size >= alignment) {
        const DWORD bytes = DWORD(size - size % alignment);
        write(p, bytes);
        p += bytes;
        size -= bytes;
      } else {
        const size_t bytes = std::min(size, sizeof(tail) - used);
        memcpy(tail + used, p, bytes);
        used += bytes;
        p += bytes;
        size -= bytes;
        if (used == sizeof(tail)) {
          write(tail, DWORD(used));
          used = 0;
        }
      }
    }
  }
  // Во время прямой записи блок остаётся доступен для проверки контрольной
  // суммы.
  template <class Check>
  void appendChecked(const void *data, size_t n, Check check) {
    auto p = static_cast<const unsigned char *>(data);
    DWORD aligned = DWORD(n - n % alignment);
    if (!used && aligned && !(reinterpret_cast<uintptr_t>(p) % alignment)) {
      writeWhile(p, aligned, check);
      append(p + aligned, n - aligned);
    } else {
      check();
      append(p, n);
    }
  }
  // Когда первая часть блока записана, освободившуюся память можно
  // заполнить следующим сжатым блоком, пока диск принимает вторую часть.
  template <class Check, class Read>
  bool appendAndRead(void *data, DWORD n, DWORD nextBytes, Check checksum,
                     Read read) {
    const DWORD prefix = (nextBytes + alignment - 1) & ~(alignment - 1);
    if (used || n % alignment || prefix >= n || n - prefix < (256u << 10))
      return false;
    auto p = static_cast<unsigned char *>(data);
    writeWhile(p, prefix, checksum);
    writeWhile(p + prefix, n - prefix, read);
    return true;
  }
  // Дополнение нулями не входит в длину восстановленного файла.
  void finish() {
    if (!used)
      return;
    FILE_END_OF_FILE_INFO end{};
    end.EndOfFile.QuadPart = written + used;
    DWORD padded = DWORD((used + alignment - 1) & ~(alignment - 1));
    memset(tail + used, 0, padded - used);
    write(tail, padded);
    if (!SetFileInformationByHandle(file, FileEndOfFileInfo, &end, sizeof(end)))
      CabinetError("Set decoded size");
  }

private:
  HANDLE file;
  uint64_t written = 0;
  size_t used = 0;
  alignas(alignment) unsigned char tail[64 << 10];
  void write(const void *p, DWORD n) {
    writeWhile(p, n, [] {});
  }
  template <class Check> void writeWhile(const void *p, DWORD n, Check check) {
    OVERLAPPED operation{};
    operation.Offset = DWORD(written);
    operation.OffsetHigh = DWORD(written >> 32);

    DWORD done;
    if (!WriteFile(file, p, n, &done, &operation) &&
        GetLastError() != ERROR_IO_PENDING)
      CabinetError("Write decoded sectors");
    try {
      check();
    } catch (...) {
      GetOverlappedResult(file, &operation, &done, TRUE);
      throw;
    }
    if (!GetOverlappedResult(file, &operation, &done, TRUE))
      CabinetError("Complete sector write");
    if (done != n)
      throw std::runtime_error("Incomplete sector write");
    written += n;
  }
};
