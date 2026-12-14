// Общие данные двух деревьев ISO 9660/Joliet. Оба дерева описывают одни и те же
// сектора файлов. Дескрипторы каталогов удерживаются до завершения чтения.
#pragma once
#include "../Cabinet/Output.h"
#include <array>
#include <deque>
#include <filesystem>
#include <vector>

namespace iso {
constexpr DWORD sector = 2048, maxExtent = 0xfffff800;
inline uint64_t blocks(uint64_t bytes) {
  return bytes / sector + (bytes % sector != 0);
}
struct Entry {
  std::filesystem::path path;
  std::string id[2];
  FILETIME time{};
  uint64_t size{};
  DWORD extent{}, start[2]{}, dirBytes[2]{};
  WORD number[2]{};
  bool folder{};
  Entry *parent{};
  std::vector<Entry *> children[2];
  CabHandle lock;
};
struct Plan {
  std::deque<Entry> entries;
  std::vector<Entry *> dirs[2], files;
  DWORD tables[2][2]{}, tableSize[2]{}, sectors{};
};
// Обходит исходное дерево и назначает адрес каждого экстента до начала записи.
void Layout(const std::filesystem::path &source, Plan &plan);
// Считает размер каталога либо записывает его записи в предварительно
// обнулённую память.
DWORD Records(const Entry &dir, int tree, BYTE *out);
// Записывает системную область, описатели тома, таблицы путей и оба дерева
// каталогов.
void WriteMetadata(const Plan &plan, HANDLE file);
// Заполняет заранее назначенные диапазоны образа ограниченным числом
// работников.
void WritePayload(const Plan &plan, HANDLE file, unsigned workers,
                  bool progress);
// Полная запись по явному смещению. Событие принадлежит вызывающему потоку.
void WriteAt(HANDLE file, HANDLE event, uint64_t offset, const BYTE *data,
             DWORD size);
} // namespace iso
// Обрабатывает поддерживаемые варианты команды pack; остальные принимает общий
// парсер.
bool TryCreateISO(int argc, wchar_t **argv);
