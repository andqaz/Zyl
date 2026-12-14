// Получает проверенные записи ZIP по каналу из ядра. Кодировщик 7z может
// читать их в произвольном порядке. Файлы по входным именам не открываются.
#include "SevenPlan.h"
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <memory>
#include <stdexcept>

namespace {
void ReadExact(void *ptr, size_t size) {
  if (size && fread(ptr, 1, size, stdin) != size)
    throw std::runtime_error("Incomplete 7z input");
}
} // namespace

// Записывает 7z в унаследованный файл. Лимиты проверяются до выделения памяти.
void PackSevenMemory(bool demand, bool sequential) {
  auto out = GetStdHandle(STD_OUTPUT_HANDLE);
  if (GetFileType(out) != FILE_TYPE_DISK ||
      GetFileType(GetStdHandle(STD_INPUT_HANDLE)) != FILE_TYPE_PIPE)
    throw std::runtime_error("Invalid 7z handles");
  if (_setmode(_fileno(stdin), _O_BINARY) == -1)
    throw std::runtime_error("7z input mode");
  DWORD count{};
  ReadExact(&count, sizeof(count));
  if (!count || count > 131072)
    throw std::runtime_error("Invalid 7z count");
  SevenPlan plan;
  plan.sequential = sequential;
  if (demand)
    plan.demand = true;
  else
    plan.contents.resize(count);
  plan.entries.reserve(count);
  size_t names = 0;
  for (DWORD i = 0; i < count; ++i) {
    DWORD h[5]{};
    ReadExact(h, sizeof(h));
    names += h[0];
    DWORD high{};
    if (demand)
      ReadExact(&high, sizeof(high));
    const auto size = (static_cast<unsigned long long>(high) << 32) | h[1];
    if (size > INT64_MAX - plan.bytes)
      throw std::runtime_error("7z size overflow");
    plan.bytes += size;
    if (!h[0] || h[0] > 32767 || names > (8u << 20) ||
        (!demand && size > (8u << 20)) ||
        (!demand && plan.bytes > (32u << 20)) ||
        ((h[2] & ~1u) != FILE_ATTRIBUTE_DIRECTORY &&
         (h[2] & ~1u) != FILE_ATTRIBUTE_ARCHIVE) ||
        ((h[2] & FILE_ATTRIBUTE_DIRECTORY) && size))
      throw std::runtime_error("Invalid 7z input");
    auto &e = plan.entries.emplace_back();
    e.name.resize(h[0]);
    ReadExact(e.name.data(), h[0] * sizeof(wchar_t));
    e.size = size;
    e.attributes = h[2];
    e.modified = {h[3], h[4]};
    if (demand)
      continue;
    plan.contents[i].resize(h[1]);
    ReadExact(plan.contents[i].data(), h[1]);
  }
  wchar_t exe[32768];
  auto n = GetModuleFileNameW(nullptr, exe, 32768);
  if (!n || n >= 32768)
    throw std::runtime_error("7z path");
  auto path = std::filesystem::path(exe).parent_path() / L"7z.dll";
  std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)> lib(
      LoadLibraryExW(path.c_str(), nullptr,
                     LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                         LOAD_LIBRARY_SEARCH_SYSTEM32),
      FreeLibrary);
  if (!lib)
    throw std::runtime_error("7z.dll");
  plan.write(lib.get(), out, false);
}
