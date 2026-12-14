// Пишет стандартные gzip members через комплектную libdeflate. Ограниченный
// блок позволяет переиспользовать контекст и буферы на файлах любого размера.
#include "SingleStream.h"
#include "../Cabinet/Output.h"
#include <memory>
#include <vector>

template <typename T> static T Export(HMODULE lib, const char *name) {
  auto fn = reinterpret_cast<T>(GetProcAddress(lib, name));
  if (!fn)
    throw std::runtime_error("Incomplete libdeflate installation");
  return fn;
}
void EncodeGzip(HMODULE lib, HANDLE input, HANDLE output, int level) {
  constexpr DWORD block = 256 << 10;
  auto alloc = Export<void *(*)(int)>(lib, "libdeflate_alloc_compressor");
  auto release = Export<void (*)(void *)>(lib, "libdeflate_free_compressor");
  auto bound =
      Export<size_t (*)(void *, size_t)>(lib, "libdeflate_gzip_compress_bound");
  auto compress =
      Export<size_t (*)(void *, const void *, size_t, void *, size_t)>(
          lib, "libdeflate_gzip_compress");
  std::unique_ptr<void, decltype(release)> ctx(alloc(level == 1   ? 3
                                                     : level == 5 ? 8
                                                                  : 12),
                                               release);
  if (!ctx)
    throw std::bad_alloc();
  std::vector<char> in(block), out(bound(ctx.get(), block));
  bool first = true;
  for (;;) {
    DWORD used;
    if (!ReadFile(input, in.data(), block, &used, nullptr))
      CabinetError("Read gzip input");
    if (!used && !first)
      return;
    first = false;
    auto size = compress(ctx.get(), in.data(), used, out.data(), out.size());
    DWORD written;
    if (!size ||
        !WriteFile(output, out.data(), DWORD(size), &written, nullptr) ||
        written != size)
      throw std::runtime_error("Cannot write gzip member");
    if (!used)
      return;
  }
}

bool DecodeGzipMembers(HMODULE lib, HANDLE input, HANDLE output, uint64_t size) {
  if (!size || size > (8u << 20))
    return false;
  auto alloc = Export<void *(*)()>(lib, "libdeflate_alloc_decompressor");
  auto release = Export<void (*)(void *)>(lib, "libdeflate_free_decompressor");
  auto decode = Export<int (*)(void *, const void *, size_t, void *, size_t,
                               size_t *, size_t *)>(
      lib, "libdeflate_gzip_decompress_ex");
  std::unique_ptr<void, decltype(release)> ctx(alloc(), release);
  if (!ctx)
    throw std::bad_alloc();
  std::unique_ptr<char[]> src(new char[size_t(size)]);
  DWORD got = 0;
  if (!ReadFile(input, src.get(), DWORD(size), &got, nullptr) || got != size)
    CabinetError("Read gzip");
  // Zyl пишет блоки по 256 КиБ. Для длинного внешнего блока обработку
  // продолжит потоковый декодер с начала файла без ограничения на выход.
  constexpr size_t capacity = 1u << 20;
  std::unique_ptr<char[]> dst(new char[capacity]);
  size_t used = 0;
  for (size_t pos = 0; pos < size;) {
    size_t consumed = 0, written = 0;
    const int result = decode(ctx.get(), src.get() + pos, size_t(size) - pos,
                              dst.get() + used, capacity - used, &consumed, &written);
    constexpr int insufficientSpace = 3;
    if (result == insufficientSpace && used) {
      WriteCabBytes(output, dst.get(), DWORD(used));
      used = 0;
      continue;
    }
    if (result == insufficientSpace)
      return false;
    if (result || !consumed)
      return false;
    used += written;
    pos += consumed;
    if (used == capacity) {
      WriteCabBytes(output, dst.get(), DWORD(used));
      used = 0;
    }
  }
  if (used)
    WriteCabBytes(output, dst.get(), DWORD(used));
  return true;
}
