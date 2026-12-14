// Общие пути установки и суточное ограничение фоновых проверок.
// Переносимая сборка без каталога versions не запускает агент обновления.
#pragma once
#include <filesystem>
#include <string>
#include <windows.h>

namespace zylupdate {
namespace fs = std::filesystem;

inline fs::path InstallRoot(const fs::path &home) {
  return home.parent_path().filename() == L"versions"
             ? home.parent_path().parent_path()
             : home;
}

inline bool Managed(const fs::path &home) {
  return GetFileAttributesW(
             (InstallRoot(home) / L"updater" / L"worker.ps1").c_str()) !=
         INVALID_FILE_ATTRIBUTES;
}

// Операции разделяют дескриптор чтения. Агент только опрашивает доступность
// записи.
class ArchiveWork {
  HANDLE handle = INVALID_HANDLE_VALUE;

public:
  explicit ArchiveWork(const fs::path &home, bool busy = true) {
    if (!busy || !Managed(home))
      return;
    do {
      handle = CreateFileW(
          (InstallRoot(home) / L"update-state/archive-work").c_str(),
          GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
      if (handle != INVALID_HANDLE_VALUE ||
          GetLastError() != ERROR_SHARING_VIOLATION)
        break;
      Sleep(1);
    } while (true);
  }
  ~ArchiveWork() {
    if (handle != INVALID_HANDLE_VALUE)
      CloseHandle(handle);
  }
  ArchiveWork(const ArchiveWork &) = delete;
  ArchiveWork &operator=(const ArchiveWork &) = delete;
};

// Проверка срока выполняется в вызывающем процессе. Эксклюзивное открытие
// метки не даёт двум одновременно завершившимся операциям запустить два агента.
inline bool Request(const fs::path &home, bool manual = false) {
  auto root = InstallRoot(home);
  if (!Managed(home))
    return false;
  auto state = root / L"update-state";
  if (GetFileAttributesW((state / L"stopping").c_str()) !=
      INVALID_FILE_ATTRIBUTES)
    return false;
  if (!manual && GetFileAttributesW((state / L"disabled").c_str()) !=
                     INVALID_FILE_ATTRIBUTES)
    return false;
  auto marker = state / L"last-check";
  HANDLE file =
      CreateFileW(marker.c_str(), GENERIC_READ | FILE_WRITE_ATTRIBUTES, 0,
                  nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    return false;
  bool existing = GetLastError() == ERROR_ALREADY_EXISTS;
  FILETIME previous{}, now{};
  GetSystemTimeAsFileTime(&now);
  GetFileTime(file, nullptr, nullptr, &previous);
  auto ticks = [](FILETIME v) {
    return (ULONGLONG(v.dwHighDateTime) << 32) | v.dwLowDateTime;
  };
  constexpr ULONGLONG day = 24ULL * 60 * 60 * 10000000;
  if (!manual && existing && ticks(now) >= ticks(previous) &&
      ticks(now) - ticks(previous) < day) {
    CloseHandle(file);
    return false;
  }
  wchar_t system[MAX_PATH]{};
  GetSystemDirectoryW(system, MAX_PATH);
  auto exe = fs::path(system) / L"WindowsPowerShell/v1.0/powershell.exe";
  std::wstring cmd =
      L"\"" + exe.wstring() +
      L"\" -NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File \"" +
      (root / L"updater/worker.ps1").wstring() + L"\"" +
      (manual ? L" -Manual" : L"");
  STARTUPINFOW si{sizeof(si)};
  PROCESS_INFORMATION pi{};
  BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                           CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS,
                           nullptr, root.c_str(), &si, &pi);
  if (ok) {
    SetFileTime(file, nullptr, nullptr, &now);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
  }
  CloseHandle(file);
  return ok != FALSE;
}
} // namespace zylupdate
