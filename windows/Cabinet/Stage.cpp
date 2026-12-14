// Публикует результат одним переименованием на томе назначения.
// Временный каталог принадлежит одной операции и очищается при ошибках.
#include "Cabinet.h"
#include "Output.h"
#include <bcrypt.h>
#include <cstdio>
namespace fs = std::filesystem;
bool DecodeCabinet(HANDLE, HANDLE, const CabinetOptions &);

bool PrepareImageLinks(const fs::path &);
bool DecodeDiskImage(HANDLE, HANDLE, const CabinetOptions &, const fs::path &,
                     bool &);
bool ExtractWithImageEngine(const CabinetOptions &, const fs::path &);

// Windows уже использует системный генератор для адресного пространства
// процесса. Обращаемся к нему напрямую без инициализации провайдера CNG.
static bool StageNonce(unsigned long long &value) {
  using Generate = BOOLEAN(WINAPI *)(PBYTE, SIZE_T);
  HMODULE module = GetModuleHandleW(L"bcryptprimitives.dll");
  const auto generate =
      module ? reinterpret_cast<Generate>(GetProcAddress(module, "ProcessPrng"))
             : nullptr;
  if (generate)
    return generate(reinterpret_cast<PBYTE>(&value), sizeof(value)) != FALSE;
  return BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&value),
                         sizeof(value), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

class Stage {
public:
  fs::path path;
  explicit Stage(const fs::path &parent) {
    for (;;) {
      unsigned long long id;
      if (!StageNonce(id))
        throw std::runtime_error("Cannot generate temporary directory name");
      path = parent / (L".zyl-extract-" + std::to_wstring(id));
      if (CreateDirectoryW(path.c_str(), nullptr))
        return;
      if (GetLastError() != ERROR_ALREADY_EXISTS)
        CabinetError("Create staging directory");
    }
  }
  ~Stage() {
    if (path.empty())
      return;
    std::error_code ec;
    fs::remove_all(path, ec);
    if (!ec)
      return;
    // Незавершённый CAB также может содержать файлы с атрибутом read-only.
    for (fs::recursive_directory_iterator i(path, ec), end; !ec && i != end;
         i.increment(ec)) {
      DWORD a = GetFileAttributesW(i->path().c_str());
      if (a != INVALID_FILE_ATTRIBUTES &&
          !(a & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
          (a & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(i->path().c_str(), a & ~FILE_ATTRIBUTE_READONLY);
    }
    fs::remove_all(path, ec);
  }
};

bool ExtractCabinet(const CabinetOptions &o) {
  auto target = fs::absolute(o.target);
  if (!o.smart && fs::exists(target))
    throw std::runtime_error("Output already exists");
  const auto ext = o.source.extension();
  const bool optical = !_wcsicmp(ext.c_str(), L".iso") ||
                       !_wcsicmp(ext.c_str(), L".img");
  CabHandle input(CreateFileW(o.source.c_str(), GENERIC_READ, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING,
                              optical
                                  ? FILE_FLAG_SEQUENTIAL_SCAN
                                  : FILE_ATTRIBUTE_NORMAL,
                              nullptr));
  if (input.value == INVALID_HANDLE_VALUE)
    CabinetError("Open CAB");
  bool decoded;
  bool keepWrapper = false;
  Stage stage(target.parent_path());
  {
    CabHandle root(CreateFileW(
        stage.path.c_str(),
        FILE_LIST_DIRECTORY | FILE_TRAVERSE | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (root.value == INVALID_HANDLE_VALUE)
      CabinetError("Open staging directory");
    FILE_ATTRIBUTE_TAG_INFO info;
    if (!GetFileInformationByHandleEx(root.value, FileAttributeTagInfo, &info,
                                      sizeof info) ||
        (info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
      throw std::runtime_error("Invalid CAB staging directory");
    if (!_wcsicmp(o.source.extension().c_str(), L".cab"))
      decoded = DecodeCabinet(input.value, root.value, o);
    else
      decoded =
          DecodeDiskImage(input.value, root.value, o, stage.path, keepWrapper);
  }
  if (!decoded) {
    if (!_wcsicmp(o.source.extension().c_str(), L".cab"))
      return false;
    // Повторный декодер должен видеть пустое дерево, даже если первый
    // уже записал несколько файлов до встречи со специальной записью.
    if (!fs::is_empty(stage.path)) {
      Stage clean(target.parent_path());
      stage.path.swap(clean.path);
    }
    if (!ExtractWithImageEngine(o, stage.path))
      return false;
    keepWrapper = PrepareImageLinks(stage.path);
  }
  auto source = stage.path;
  if (o.smart && !o.wrap && !keepWrapper) {
    fs::directory_iterator i(stage.path), end;
    if (i != end && fs::is_directory(i->symlink_status())) {
      auto dir = i->path();
      if (++i == end) {
        source = dir;
        target = target.parent_path() / dir.filename();
      }
    }
  }
  auto dest = target;
  unsigned suffix = 2;
  unsigned retries = 0;
  while (!MoveFileExW(source.c_str(), dest.c_str(), 0)) {
    DWORD error = GetLastError();
    if (fs::exists(dest)) {
      if (o.smart) {
        dest = target.wstring() + L" (" + std::to_wstring(suffix++) + L")";
        retries = 0;
        continue;
      }
    } else if ((error == ERROR_SHARING_VIOLATION ||
                error == ERROR_ACCESS_DENIED) &&
               retries < 7) {
      // Индексатор может кратковременно удерживать свежий файл в момент
      // переименования дерева. Назначение по-прежнему создаётся без замены.
      Sleep(10u << retries++);
      continue;
    }
    SetLastError(error);
    CabinetError("Publish extracted directory");
  }
  if (source == stage.path)
    stage.path.clear();
  if (o.smart)
    printf("OUTPUT %s\n", dest.u8string().c_str());
  if (o.progress)
    puts("PROGRESS 100");
  return true;
}
