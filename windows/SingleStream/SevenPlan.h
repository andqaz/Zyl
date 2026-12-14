// План быстрой упаковки 7z для Windows. Собирается до открытия результата.
// Ссылки и специальные режимы остаются у переносимого адаптера 7-Zip.
#pragma once
#include <filesystem>
#include <vector>
#include <windows.h>

struct SevenEntry {
  std::wstring name;
  DWORD attributes;
  FILETIME modified;
  unsigned long long size;
};

struct SevenPlan {
  // Только перепаковка выделяет буферы. Обычный обход не платит за
  // дополнительный вектор для каждого из сотен тысяч файлов.
  std::vector<std::vector<BYTE>> contents;
  // Для больших архивов содержимое запрашивается у ядра по индексу.
  bool demand = false;
  bool sequential = false;
  std::filesystem::path root;
  std::vector<SevenEntry> entries;
  unsigned long long bytes = 0;
  // Возвращает false для деревьев, требующих полного обработчика ссылок.
  bool prepare(const std::filesystem::path &source,
               const std::filesystem::path &target);
  // Кодирует в непубличный файл. При ошибке вызывающая сторона удаляет его.
  void write(HMODULE library, HANDLE output, bool progress) const;
};
