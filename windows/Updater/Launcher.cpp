// Постоянная точка входа Проводника и CLI. Общая блокировка защищает
// выбор каталога версии и удерживается до завершения запущенного процесса.
#include "UpdateRequest.h"
#include <fstream>
#include <shellapi.h>

namespace fs = std::filesystem;
static fs::path ReadSlot(const fs::path &root, const wchar_t *file) {
  std::ifstream in(root / L"update-state" / file);
  std::string version;
  if (!std::getline(in, version) || version.size() > 24 || version.empty() ||
      version.find_first_not_of("0123456789.") != version.npos ||
      version.front() == '.' || version.back() == '.')
    return {};
  return root / L"versions" / version;
}

// Если агент завершился после подготовки пакета, но до переключения,
// следующий запуск завершает транзакцию локально, без обращения к GitHub.
static void RecoverPending(const fs::path &root) {
  const auto state = root / L"update-state";
  const auto pending = state / L"active.next";
  if (GetFileAttributesW(pending.c_str()) == INVALID_FILE_ATTRIBUTES ||
      GetFileAttributesW((state / L"disabled").c_str()) !=
          INVALID_FILE_ATTRIBUTES)
    return;
  HANDLE agent = CreateFileW((state / L"agent.lock").c_str(), GENERIC_WRITE, 0,
                             nullptr, OPEN_ALWAYS, 0, nullptr);
  if (agent == INVALID_HANDLE_VALUE)
    return;
  HANDLE gate = CreateFileW((state / L"in-use").c_str(), GENERIC_WRITE, 0,
                            nullptr, OPEN_EXISTING, 0, nullptr);
  if (gate != INVALID_HANDLE_VALUE) {
    auto next = ReadSlot(root, L"active.next");
    if (!next.empty() && next != ReadSlot(root, L"active") &&
        GetFileAttributesW((next / L"Zyl.Desktop.exe").c_str()) !=
            INVALID_FILE_ATTRIBUTES)
      ReplaceFileW((state / L"active").c_str(), pending.c_str(),
                   (state / L"previous").c_str(), 0, nullptr, nullptr);
    CloseHandle(gate);
  }
  CloseHandle(agent);
}

static int Launch() {
  wchar_t path[32768];
  DWORD n = GetModuleFileNameW(nullptr, path, 32768);
  if (!n || n == 32768)
    return ERROR_BAD_PATHNAME;
  fs::path self(path), root = self.parent_path(),
                       state = root / L"update-state";
  RecoverPending(root);
  SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
  HANDLE use;
  do {
    use = CreateFileW((state / L"in-use").c_str(), GENERIC_READ,
                      FILE_SHARE_READ, &inheritable, OPEN_EXISTING, 0, nullptr);
    if (use != INVALID_HANDLE_VALUE)
      break;
    if (GetLastError() != ERROR_SHARING_VIOLATION)
      return GetLastError();
    Sleep(5);
  } while (true);
  auto dir = ReadSlot(root, L"active");
  if (dir.empty())
    return ERROR_INVALID_DATA;
  auto binary = dir / self.filename();
  std::wstring args = GetCommandLineW();
  STARTUPINFOW si{sizeof(si)};
  PROCESS_INFORMATION child{};
  if (GetStdHandle(STD_OUTPUT_HANDLE) || GetStdHandle(STD_INPUT_HANDLE)) {
    si.dwFlags |= STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
  }
  zylupdate::ArchiveWork work(
      root, _wcsicmp(self.filename().c_str(), L"Zyl.Desktop.exe") != 0);
  // Наследование сохраняет перенаправление stdin/stdout консоли и дескриптор
  // версии.
  if (!CreateProcessW(binary.c_str(), args.data(), nullptr, nullptr, TRUE, 0,
                      nullptr, nullptr, &si, &child)) {
    auto previous = ReadSlot(root, L"previous");
    if (previous.empty())
      return GetLastError();
    binary = previous / self.filename();
    args = GetCommandLineW();
    if (!CreateProcessW(binary.c_str(), args.data(), nullptr, nullptr, TRUE, 0,
                        nullptr, nullptr, &si, &child))
      return GetLastError();
    dir = previous;
  }
  CloseHandle(child.hThread);
  WaitForSingleObject(child.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(child.hProcess, &code);
  CloseHandle(child.hProcess);
  int argc = 0;
  auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  bool integration = argv && argc > 1 && !_wcsicmp(argv[1], L"--integration");
  bool delegated = !_wcsicmp(self.filename().c_str(), L"Zyl.Desktop.exe") &&
                   argc > 1 && argv && _wcsicmp(argv[1], L"browse") &&
                   _wcsicmp(argv[1], L"--settings");
  if (argv)
    LocalFree(argv);
  CloseHandle(use);
  if (code == 0 && !integration &&
      GetFileAttributesW((state / L"previous").c_str()) !=
          INVALID_FILE_ATTRIBUTES) {
    HANDLE gate =
        CreateFileW((state / L"in-use").c_str(), GENERIC_READ | GENERIC_WRITE,
                    0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (gate != INVALID_HANDLE_VALUE) {
      auto previous = ReadSlot(root, L"previous");
      std::error_code ec;
      auto retired = previous;
      retired += L".retired";
      bool clean = !previous.empty() && previous != dir &&
                   ReadSlot(root, L"active") == dir;
      if (clean)
        fs::rename(previous, retired, ec);
      clean = clean && !ec;
      if (clean)
        fs::remove(state / L"previous", ec);
      CloseHandle(gate);
      if (clean)
        fs::remove_all(retired, ec);
    }
  }
  if (!integration && !delegated)
    zylupdate::Request(root);
  return static_cast<int>(code);
}

int wmain() { return Launch(); }
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) { return Launch(); }
