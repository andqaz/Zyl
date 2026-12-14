// Общие параметры нативной упаковки ISO, 7z и одиночных потоков Windows.
// Неизвестные флаги передаются без изменений переносимому обработчику.
#pragma once
#include <cwchar>
#include <stdexcept>
#include <string_view>
#include <windows.h>

// Читает только параметры, поддерживаемые нативными кодировщиками.
inline bool ParsePack(int argc, wchar_t **argv, unsigned &workers,
                      bool &progress, int &level) {
  if (argc < 4 || wcscmp(argv[1], L"pack"))
    return false;
  bool positional = false;
  for (int i = 2; i < argc - 2; i++) {
    std::wstring_view flag = argv[i];
    if (flag == L"--") {
      if (i != argc - 3)
        return false;
      positional = true;
      break;
    }
    if (flag.substr(0, 2) == L"--")
      flag.remove_prefix(1);
    if (flag == L"-progress") {
      progress = true;
      continue;
    }
    auto eq = flag.find(L'=');
    auto name = flag.substr(0, eq);
    if (name != L"-j" && name != L"-level")
      return false;
    std::wstring_view value;
    if (eq != flag.npos)
      value = flag.substr(eq + 1);
    else if (++i < argc - 2)
      value = argv[i];
    else
      return false;
    if (value.size() != 1)
      return false;
    if (name == L"-level") {
      if (value != L"1" && value != L"5" && value != L"9")
        return false;
      level = value[0] - L'0';
    } else {
      if (value[0] < '0' || value[0] > '8')
        return false;
      workers = unsigned(value[0] - '0');
    }
  }
  return positional || argv[argc - 2][0] != L'-';
}

// Ждёт включения процесса в задание окна прогресса до начала записи.
// Вызывается после окончательного выбора обработчика, ровно один раз.
inline void WaitForPackOwner() {
  wchar_t gate[3]{};
  if (GetEnvironmentVariableW(L"ZYL_WAIT_FOR_OWNER", gate, 3) == 1 &&
      gate[0] == '1') {
    BYTE ok;
    DWORD n;
    if (!ReadFile(GetStdHandle(STD_INPUT_HANDLE), &ok, 1, &n, nullptr) ||
        n != 1 || ok != 1)
      throw std::runtime_error("Packing window was closed");
  }
}
