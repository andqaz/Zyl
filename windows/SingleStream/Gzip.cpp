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
