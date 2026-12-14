// Выбирает нативный путь создания ISO для Windows CLI. Образ формируется
// в эксклюзивном временном файле и публикуется только после завершения
// работников.
#include "Iso.h"
#include <cstdio>
#include <cwchar>
namespace fs = std::filesystem;
#include "../Cabinet/PackOptions.h"
bool TryCreateISO(int argc, wchar_t **argv) {
  unsigned workers = 0;
  bool progress = false;
  int level = 1;
  if (!ParsePack(argc, argv, workers, progress, level) ||
      _wcsicmp(fs::path(argv[argc - 1]).extension().c_str(), L".iso"))
    return false;
  WaitForPackOwner();
  auto src = fs::canonical(argv[argc - 2]),
       requested = fs::absolute(argv[argc - 1]);
  auto parent = fs::canonical(requested.parent_path()),
       target = parent / requested.filename();
  for (auto path = target;; path = path.parent_path()) {
    if (!_wcsicmp(path.c_str(), src.c_str()) ||
        (fs::exists(path) && fs::equivalent(path, src)))
      throw std::runtime_error("Save ISO outside the input");
    if (path == path.root_path())
      break;
  }
  if (fs::exists(target))
    throw std::runtime_error("Output already exists");
  iso::Plan plan;
  iso::Layout(src, plan);
  CabHandle file;
  for (unsigned i = 0; i < 64; ++i) {
    auto path = parent /
                (L".zyl-iso-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                 std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(i));
    file =
        CabHandle(CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, 0, nullptr,
                              CREATE_NEW, FILE_FLAG_OVERLAPPED, nullptr));
    if (file.value != INVALID_HANDLE_VALUE)
      break;
    if (GetLastError() != ERROR_FILE_EXISTS)
      CabinetError("Create temporary ISO");
  }
  if (file.value == INVALID_HANDLE_VALUE)
    CabinetError("Create temporary ISO");
  FILE_DISPOSITION_INFO discard{TRUE};
  if (!SetFileInformationByHandle(file.value, FileDispositionInfo, &discard,
                                  sizeof(discard)))
    CabinetError("Protect temporary ISO");
  FILE_END_OF_FILE_INFO eof{};
  eof.EndOfFile.QuadPart = uint64_t(plan.sectors) * iso::sector;
  if (!SetFileInformationByHandle(file.value, FileEndOfFileInfo, &eof,
                                  sizeof(eof)))
    CabinetError("Allocate ISO");
  iso::WriteMetadata(plan, file.value);
  iso::WritePayload(plan, file.value, workers, progress);
  discard.DeleteFile = FALSE;
  if (!SetFileInformationByHandle(file.value, FileDispositionInfo, &discard,
                                  sizeof(discard)))
    CabinetError("Commit ISO");
  try {
    PublishArchiveFile(file.value, target.wstring());
  } catch (...) {
    discard.DeleteFile = TRUE;
    SetFileInformationByHandle(file.value, FileDispositionInfo, &discard,
                               sizeof(discard));
    throw;
  }
  if (progress) {
    puts("PROGRESS 100");
    fflush(stdout);
  }
  return true;
}
