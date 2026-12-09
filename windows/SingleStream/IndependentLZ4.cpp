// У обычных независимых блоков LZ4 каждый сжатый блок можно прочитать целиком
// и передать результат одной записью. Заголовок и контрольную сумму кадра
// проверяем до перехода к следующему кадру. Остальные варианты читает LZ4F.
#include "../Cabinet/Output.h"
#include "SingleStream.h"
#include "SectorOutput.h"
#define LZ4_STATIC_LINKING_ONLY
#include <lz4.h>
#include <lz4frame.h>
#define XXH_STATIC_LINKING_ONLY
#include <xxhash.h>
#include <memory>

namespace {
void readExact(HANDLE input, void *p, DWORD size) {
  DWORD n;
  if (!ReadFile(input, p, size, &n, nullptr) || n != size)
    throw std::runtime_error("Incomplete LZ4 frame");
}
} // namespace
bool DecodeIndependentLZ4(HANDLE input, HANDLE output, SectorOutput *direct) {
  std::unique_ptr<char, decltype(&_aligned_free)> plain(nullptr, _aligned_free);
  size_t outputCap = 0;

  for (;;) {
    LARGE_INTEGER zero{}, start;
    if (!SetFilePointerEx(input, zero, &start, FILE_CURRENT))
      CabinetError("Locate LZ4 frame");
    unsigned char h[7];
    DWORD got;
    if (!ReadFile(input, h, sizeof(h), &got, nullptr))
      CabinetError("Read LZ4 header");
    if (!got && start.QuadPart)
      return true;
    if (got != 7 || memcmp(h, "\x04\x22\x4d\x18", 4) || h[4] != 0x64) {
      if (!SetFilePointerEx(input, start, nullptr, FILE_BEGIN))
        CabinetError("Rewind LZ4 frame");
      return false;
    }
    const unsigned id = h[5] >> 4;
    if (id < 4 || id > 7 || h[5] != (id << 4) ||
        h[6] != ((XXH32(h + 4, 2, 0) >> 8) & 255))
      throw std::runtime_error("Invalid LZ4 header");
    const size_t block = size_t(1) << (8 + 2 * id);
    XXH32_state_t check;
    XXH32_reset(&check, 0);
    uint32_t desc;
    readExact(input, &desc, sizeof(desc));
    bool prefetched = false;
    while (desc) {
      DWORD size = desc & 0x7fffffff;
      if (!size) {
        readExact(input, &desc, sizeof(desc));
        continue;
      }
      if (size > block)
        throw std::runtime_error("Invalid LZ4 block size");
      if (block > outputCap) {
        plain.reset(static_cast<char *>(_aligned_malloc(
            LZ4_DECOMPRESS_INPLACE_BUFFER_SIZE(block) + sizeof(desc),
            SectorOutput::alignment)));
        if (!plain)
          throw std::bad_alloc();
        outputCap = block;
      }
      char *data = plain.get();
      int bytes = size;
      // Следующий заголовок лежит сразу за блоком. Сохраняем его до того,
      // как декодер повторно использует тот же буфер для распакованных данных.
      if (desc >> 31) {
        if (!prefetched)
          readExact(input, data, size + sizeof(desc));
        memcpy(&desc, data + size, sizeof(desc));
      } else {
        char *packed = data + LZ4_DECOMPRESS_INPLACE_BUFFER_SIZE(block) - size;
        if (prefetched)
          memmove(packed, data, size + sizeof(desc));
        else
          readExact(input, packed, size + sizeof(desc));
        memcpy(&desc, packed + size, sizeof(desc));
        bytes = LZ4_decompress_safe(packed, data, size, int(block));
        if (bytes < 0)
          throw std::runtime_error("Invalid LZ4 block");
      }
      prefetched = false;
      const DWORD nextSize = desc & 0x7fffffff;
      if (direct && nextSize && nextSize <= block) {
        prefetched = direct->appendAndRead(
            data, bytes, nextSize + sizeof(desc),
            [&]() noexcept { XXH32_update(&check, data, bytes); },
            [&]() { readExact(input, data, nextSize + sizeof(desc)); });
        if (prefetched)
          continue;
      }
      if (direct) {
        direct->appendChecked(
            data, bytes, [&]() noexcept { XXH32_update(&check, data, bytes); });
        continue;
      }
      XXH32_update(&check, data, bytes);
      DWORD n;
      if (!WriteFile(output, data, bytes, &n, nullptr) || n != DWORD(bytes))
        CabinetError("Write LZ4 block");
    }
    uint32_t stored;
    readExact(input, &stored, 4);
    if (stored != XXH32_digest(&check))
      throw std::runtime_error("Invalid LZ4 checksum");
  }
}
