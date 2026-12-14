// Направляет однопоточные CAB-потоки в Windows Cabinet API. Полное ядро
// загружается из каталога программы только для команд, которым оно требуется.
#include "../Cabinet/FileProgress.h"
#include "../IsoWriter/Iso.h"
#include "../SingleStream/SingleStream.h"
#include "Cabinet.h"
#include "../ArchiveSignature.h"
#include <cstdio>
#include <string_view>
#include <vector>
#include <windows.h>

static bool ParseCabinet(int argc, wchar_t **argv, CabinetOptions &o) {
  if (argc < 4 || wcscmp(argv[1], L"extract"))
    return false;
  int i = 2;
  for (; i < argc - 2; ++i) {
    std::wstring_view flag(argv[i]);
    if (flag == L"--") {
      ++i;
      break;
    }
    if (flag.size() < 2 || flag.front() != L'-')
      return false;
    flag.remove_prefix(flag[1] == L'-' ? 2 : 1);
    auto equal = flag.find(L'=');
    auto key = flag.substr(0, equal);
    auto value =
        equal == flag.npos ? std::wstring_view{} : flag.substr(equal + 1);
    if (key == L"j" || key == L"cp") {
      if (equal == flag.npos) {
        if (++i >= argc - 2)
          return false;
        value = argv[i];
      }
      if (key == L"cp") {
        if (value != L"0")
          return false;
      } else {
        if (value.size() != 1 || value[0] < L'0' || value[0] > L'8')
          return false;
        o.workers = unsigned(value[0] - L'0');
      }
    } else {
      if (equal != flag.npos)
        return false;
      if (key == L"smart")
        o.smart = true;
      else if (key == L"wrap")
        o.wrap = true;
      else if (key == L"progress")
        o.progress = true;
      else
        return false;
    }
  }
  if (argc - i != 2 || argv[i][0] == L'-')
    return false;
  o.source = argv[i];
  o.target = argv[i + 1];
  auto ext = o.source.extension().wstring();
  if (!_wcsicmp(ext.c_str(), L".cab") || !_wcsicmp(ext.c_str(), L".wim"))
    return zyl::MatchesHeader(o.source, ext.c_str());
  return (!_wcsicmp(ext.c_str(), L".iso") || !_wcsicmp(ext.c_str(), L".img") ||
          !_wcsicmp(ext.c_str(), L".dmg")) && zyl::MatchesHeader(o.source, ext.c_str());
}

bool ReadWimMember(const std::filesystem::path &, std::wstring);

// Внутренний канал потоковой перепаковки в 7z.
void PackSevenMemory(bool demand, bool sequential);

int wmain(int argc, wchar_t **argv) {
  try {
    // Go читает исходную командную строку. Локальным парсерам передаём прежний набор флагов.
    if (argc > 2 && (!wcscmp(argv[1], L"pack") || !wcscmp(argv[1], L"extract")) &&
        !wcscmp(argv[2], L"-progress-files")) {
      fileprogress::enabled = true;
      for (int i = 2; i < argc; ++i) argv[i] = argv[i+1];
      --argc;
    }
    if (argc == 2 && (!wcscmp(argv[1], L"--seven-memory-v1") ||
                      !wcscmp(argv[1], L"--seven-demand-v2") ||
                      !wcscmp(argv[1], L"--seven-stream-v3"))) {
      PackSevenMemory(wcscmp(argv[1], L"--seven-memory-v1") != 0,
                      !wcscmp(argv[1], L"--seven-stream-v3"));
      return 0;
    }
    if (TryCreateISO(argc, argv))
      return 0;
    if (TrySingleStream(argc, argv))
      return 0;
    const bool plain = argc == 4 && argv[2][0] != L'-';
    const bool viewer = argc == 7 && !wcscmp(argv[2], L"-cp") &&
                        !wcscmp(argv[3], L"0") && !wcscmp(argv[4], L"--");
    if ((plain || viewer) && !wcscmp(argv[1], L"read") &&
        !_wcsicmp(std::filesystem::path(argv[argc - 2]).extension().c_str(),
                  L".wim") &&
        zyl::MatchesHeader(argv[argc - 2], L".wim") &&
        ReadWimMember(argv[argc - 2], argv[argc - 1]))
      return 0;
    CabinetOptions o;
    if (ParseCabinet(argc, argv, o) && ExtractCabinet(o))
      return 0;
    std::vector<wchar_t> path(32768);
    DWORD n = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
    if (!n || n == path.size())
      throw std::runtime_error("Cannot locate zyl.exe");
    auto dll =
        std::filesystem::path(path.data()).parent_path() / L"zyl-core.dll";
    HMODULE core = LoadLibraryExW(dll.c_str(), nullptr,
                                  LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                      LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto run =
        core
            ? reinterpret_cast<int (*)()>(GetProcAddress(core, "ZylRunCommand"))
            : nullptr;
    if (!run)
      throw std::runtime_error("Cannot load zyl-core.dll");
    return run();
  } catch (const std::exception &e) {
    fprintf(stderr, "%s\n", e.what());
    return 1;
  }
}
