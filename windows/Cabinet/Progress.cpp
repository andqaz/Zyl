// Суммирует размеры из таблицы CFFILE для окна прогресса. Каталог читается
// последовательно с фиксированным буфером независимо от количества записей.
#include "Output.h"
#include <array>
#include <cstdint>
#include <cstring>

uint64_t CabinetTotalBytes(HANDLE input, unsigned files) {
  LARGE_INTEGER pos{};
  pos.QuadPart = 16;
  DWORD offset = 0, n;
  if (!SetFilePointerEx(input, pos, nullptr, FILE_BEGIN) ||
      !ReadFile(input, &offset, sizeof(offset), &n, nullptr) ||
      n != sizeof(offset))
    throw std::runtime_error("Incomplete CAB header");
  pos.QuadPart = offset;
  if (!SetFilePointerEx(input, pos, nullptr, FILE_BEGIN))
    CabinetError("Read CAB table");
  std::array<unsigned char, 16384> buf;
  DWORD i = 0, end = 0;
  auto byte = [&] {
    if (i == end) {
      if (!ReadFile(input, buf.data(), DWORD(buf.size()), &end, nullptr) ||
          !end)
        throw std::runtime_error("Incomplete CAB file table");
      i = 0;
    }
    return buf[i++];
  };
  uint64_t total = 0;
  for (unsigned f = 0; f < files; ++f) {
    unsigned char hdr[16];
    for (auto &b : hdr)
      b = byte();
    DWORD size;
    memcpy(&size, hdr, sizeof(size));
    total += size;
    for (unsigned name = 0; byte(); ++name)
      if (name >= 65535)
        throw std::runtime_error("Invalid CAB filename");
  }
  return total;
}
