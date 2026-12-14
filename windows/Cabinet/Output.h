// Безопасная запись членов CAB относительно удерживаемого каталога.
// Каждый компонент открывается отдельно без перехода по точкам повторной
// обработки.
#pragma once
#include <string>
#include <system_error>
#include <utility>
#include <windows.h>

inline void CabinetError(const char *op) {
  throw std::system_error(GetLastError(), std::system_category(), op);
}

struct CabHandle {
  HANDLE value = INVALID_HANDLE_VALUE;
  CabHandle() = default;
  explicit CabHandle(HANDLE h) : value(h) {}
  ~CabHandle() {
    if (value != INVALID_HANDLE_VALUE)
      CloseHandle(value);
  }
  CabHandle(const CabHandle &) = delete;
  CabHandle(CabHandle &&h) noexcept
      : value(std::exchange(h.value, INVALID_HANDLE_VALUE)) {}
  CabHandle &operator=(CabHandle &&h) noexcept {
    std::swap(value, h.value);
    return *this;
  }
};

struct CabMember {
  std::wstring name;
  DWORD size;
  WORD date, time, attr;
  FILETIME modified{};
};

class CabinetDirectory {
  HANDLE root;
  CabHandle directory;
  std::wstring cached;

public:
  explicit CabinetDirectory(HANDLE root) : root(root) {}
  // Создаёт второе имя ранее извлечённого файла внутри рабочего дерева.
  bool link(const std::wstring &source, const std::wstring &target);
  HANDLE ensureDirectory(const std::wstring &path);
  CabHandle create(const std::wstring &name, bool asynchronous = false);
};

void WriteCabBytes(HANDLE file, const void *data, DWORD size);
void FinishCabFile(HANDLE file, const CabMember &member);

// Публикует удерживаемый файл по абсолютному пути, сохраняя существующее назначение.
void PublishArchiveFile(HANDLE file, const std::wstring &full);
