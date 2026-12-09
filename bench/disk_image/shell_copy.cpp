// Копирует все элементы смонтированного ISO синхронной операцией оболочки
// Windows. Отдельный процесс позволяет измерить ресурсы копирования.
#include <windows.h>
#include <shellapi.h>
#include <string>
int wmain(int argc, wchar_t **argv) {
  if (argc != 3)
    return 1;
  std::wstring source = std::wstring(argv[1]) + L"\\*", target = argv[2];
  source.push_back(0);
  target.push_back(0);
  SHFILEOPSTRUCTW op{};
  op.wFunc = FO_COPY;
  op.pFrom = source.c_str();
  op.pTo = target.c_str();
  op.fFlags =
      FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_NOCONFIRMMKDIR;
  int status = SHFileOperationW(&op);
  return status ? status : op.fAnyOperationsAborted;
}
