// Передаёт многосекционный DMG или неподдержанную файловую систему полному
// движку из поставки. Дочерний процесс наследует задание и каналы окна
// прогресса.
#include "Cabinet.h"
#include "Output.h"

bool ExtractWithImageEngine(const CabinetOptions &options,
                            const std::filesystem::path &stage) {
  std::wstring exe(512, 0);
  for (;;) {
    DWORD size = GetModuleFileNameW(nullptr, exe.data(), DWORD(exe.size()));
    if (!size)
      CabinetError("Locate disk image engine");
    if (size < exe.size()) {
      exe.resize(size);
      break;
    }
    exe.resize(exe.size() * 2);
  }
  auto engine = std::filesystem::path(exe).parent_path() / L"7z.exe";
  if (!std::filesystem::is_regular_file(engine))
    return false;
  // Оба пути абсолютны и заканчиваются именем файла или рабочего каталога.
  auto src = std::filesystem::absolute(options.source);
  std::wstring command = L"\"" + engine.wstring() +
                         L"\" x -y -aos -bso0 -mmt=" +
                         std::to_wstring(options.workers ? options.workers : 8);
  if (options.progress)
    command += L" -bsp1";
  command += L" \"-o" + stage.wstring() + L"\" -- \"" + src.wstring() + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(engine.c_str(), command.data(), nullptr, nullptr, TRUE, 0,
                      nullptr, nullptr, &si, &pi))
    CabinetError("Start disk image engine");
  CabHandle process(pi.hProcess), thread(pi.hThread);
  DWORD code;
  if (WaitForSingleObject(process.value, INFINITE) != WAIT_OBJECT_0 ||
      !GetExitCodeProcess(process.value, &code))
    CabinetError("Wait for disk image engine");
  if (code != 0)
    throw std::runtime_error("Disk image extraction failed (" +
                             std::to_string(code) + ")");
  return true;
}
