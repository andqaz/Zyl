// Создаёт файлы исключительно относительно дескриптора рабочей папки.
// Время и атрибут чтения устанавливаются перед закрытием дескриптора.
#include "Output.h"
#include <algorithm>
#include <vector>
#include <winternl.h>

static bool CabinetDeviceName(const std::wstring &name) {
  auto stem = name.substr(0, name.find(L'.'));
  while (!stem.empty() && stem.back() == L' ')
    stem.pop_back();
  if (!_wcsicmp(stem.c_str(), L"CON") || !_wcsicmp(stem.c_str(), L"PRN") ||
      !_wcsicmp(stem.c_str(), L"AUX") || !_wcsicmp(stem.c_str(), L"NUL") ||
      !_wcsicmp(stem.c_str(), L"CONIN$") || !_wcsicmp(stem.c_str(), L"CONOUT$"))
    return true;
  return stem.size() == 4 &&
         (!_wcsnicmp(stem.c_str(), L"COM", 3) ||
          !_wcsnicmp(stem.c_str(), L"LPT", 3)) &&
         wcschr(L"123456789¹²³", stem[3]);
}

static void ValidateComponent(const std::wstring &name) {
  if (name.empty() || name.size() > 255 || name.back() == L'.' ||
      name.back() == L' ' || name.find_first_of(L"/\\:\"<>|?*") != name.npos ||
      std::any_of(name.begin(), name.end(), [](wchar_t c) { return c < 32; }))
    throw std::runtime_error("Invalid CAB path component");
  // В Win32 зарезервированные имена устройств не являются обычными файлами.
  if (CabinetDeviceName(name))
    throw std::runtime_error("Reserved CAB filename");
}

static CabHandle OpenChild(HANDLE parent, const std::wstring &name, bool dir,
                           bool asynchronous = false) {
  ValidateComponent(name);
  UNICODE_STRING u{USHORT(name.size() * 2), USHORT(name.size() * 2),
                   const_cast<wchar_t *>(name.data())};
  OBJECT_ATTRIBUTES oa;
  InitializeObjectAttributes(&oa, &u, OBJ_CASE_INSENSITIVE, parent, nullptr);
  HANDLE raw;
  IO_STATUS_BLOCK io{};
  NTSTATUS rc =
      NtCreateFile(&raw,
                   (dir ? FILE_TRAVERSE | FILE_LIST_DIRECTORY : GENERIC_WRITE) |
                       FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                   &oa, &io, nullptr, FILE_ATTRIBUTE_NORMAL,
                   dir ? FILE_SHARE_READ | FILE_SHARE_WRITE : FILE_SHARE_READ,
                   dir ? FILE_OPEN_IF : FILE_CREATE,
                   (asynchronous ? 0 : FILE_SYNCHRONOUS_IO_NONALERT) |
                       FILE_OPEN_REPARSE_POINT |
                       (dir ? FILE_DIRECTORY_FILE : FILE_NON_DIRECTORY_FILE),
                   nullptr, 0);
  if (rc < 0) {
    SetLastError(RtlNtStatusToDosError(rc));
    CabinetError("Create CAB member");
  }
  CabHandle h(raw);
  if (dir) {
    FILE_ATTRIBUTE_TAG_INFO info;
    if (!GetFileInformationByHandleEx(raw, FileAttributeTagInfo, &info,
                                      sizeof(info)))
      CabinetError("Read directory attributes");
    if (info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
      throw std::runtime_error("CAB directory is a reparse point");
  }
  return h;
}

CabHandle CabinetDirectory::create(const std::wstring &path,
                                   bool asynchronous) {
  auto sep = path.rfind(L'\\');
  if (sep == path.npos)
    return OpenChild(root, path, false, asynchronous);
  auto parent = path.substr(0, sep);
  if (parent.empty())
    throw std::runtime_error("Invalid CAB parent");
  return OpenChild(ensureDirectory(parent), path.substr(sep + 1), false,
                   asynchronous);
}

HANDLE CabinetDirectory::ensureDirectory(const std::wstring &parent) {
  if (cached != parent) {
    CabHandle current;
    size_t start = 0;
    for (;;) {
      auto end = parent.find(L'\\', start);
      current = OpenChild(current.value == INVALID_HANDLE_VALUE ? root
                                                                : current.value,
                          parent.substr(start, end - start), true);
      if (end == parent.npos)
        break;
      start = end + 1;
    }
    directory = std::move(current);
    cached = parent;
  }
  return directory.value;
}

void WriteCabBytes(HANDLE file, const void *data, DWORD size) {
  DWORD wrote;
  if (!WriteFile(file, data, size, &wrote, nullptr) || wrote != size)
    CabinetError("Write CAB member");
}

void FinishCabFile(HANDLE file, const CabMember &m) {
  FILETIME local{}, utc{};
  if ((m.modified.dwLowDateTime || m.modified.dwHighDateTime) &&
      !SetFileTime(file, nullptr, nullptr, &m.modified))
    CabinetError("Set image timestamp");
  if (m.date && DosDateTimeToFileTime(m.date, m.time, &local) &&
      LocalFileTimeToFileTime(&local, &utc) &&
      !SetFileTime(file, nullptr, nullptr, &utc))
    CabinetError("Set CAB timestamp");
  if (m.attr & FILE_ATTRIBUTE_READONLY) {
    FILE_BASIC_INFO info{};
    info.FileAttributes = FILE_ATTRIBUTE_READONLY;
    if (!SetFileInformationByHandle(file, FileBasicInfo, &info, sizeof(info)))
      CabinetError("Set CAB attributes");
  }
}

// Переименование удерживаемого дескриптора исключает повторное открытие
// по пути между завершением кодека и публикацией результата.
void PublishArchiveFile(HANDLE file, const std::wstring &full) {
  const auto bytes = full.size() * sizeof(wchar_t);
  std::vector<unsigned char> storage(sizeof(FILE_RENAME_INFO) + bytes);
  auto *info = reinterpret_cast<FILE_RENAME_INFO *>(storage.data());
  info->FileNameLength = DWORD(bytes);
  memcpy(info->FileName, full.data(), bytes);
  if (!SetFileInformationByHandle(file, FileRenameInfo, info,
                                  DWORD(storage.size())))
    CabinetError("Publish stream output");
}

// Нативный вызов позволяет создать ссылку относительно проверенного каталога,
// сохранив запрет на замену файлов и переход через точки повторной обработки.
extern "C" NTSTATUS NTAPI NtSetInformationFile(HANDLE, PIO_STATUS_BLOCK, PVOID,
                                               ULONG, FILE_INFORMATION_CLASS);
bool CabinetDirectory::link(const std::wstring &source,
                            const std::wstring &target) {
  auto sep = target.rfind(L'\\');
  auto leaf = target.substr(sep + 1);
  ValidateComponent(leaf);
  if (sep == 0 || source.size() > 32766)
    return false;
  constexpr ULONG dontReparse = 0x1000; // OBJ_DONT_REPARSE
  UNICODE_STRING name{USHORT(source.size() * 2), USHORT(source.size() * 2),
                      const_cast<wchar_t *>(source.data())};
  OBJECT_ATTRIBUTES oa;
  InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | dontReparse,
                             root, nullptr);
  IO_STATUS_BLOCK io{};
  HANDLE raw;
  // Если открыть оригинал не удаётся, декодируем отдельную копию.
  if (NtCreateFile(&raw, DELETE | SYNCHRONIZE, &oa, &io, nullptr, 0,
                   FILE_SHARE_READ, FILE_OPEN,
                   FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT,
                   nullptr, 0) < 0)
    return false;
  CabHandle original(raw);
  struct LinkInfo {
    BOOLEAN replace;
    HANDLE directory;
    ULONG bytes;
    wchar_t filename[255];
  } info{};
  info.directory =
      sep == target.npos ? root : ensureDirectory(target.substr(0, sep));
  info.bytes = ULONG(leaf.size() * sizeof(wchar_t));
  memcpy(info.filename, leaf.data(), info.bytes);
  constexpr auto linkInfo =
      static_cast<FILE_INFORMATION_CLASS>(11); // FileLinkInformation
  return NtSetInformationFile(raw, &io, &info, sizeof(info), linkInfo) >= 0;
}
