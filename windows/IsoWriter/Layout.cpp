// Планирует каталог ISO из метаданных Win32. Имена Joliet сохраняются в UCS-2,
// а совпадающие ASCII-псевдонимы получают уникальный суффикс внутри каталога.
#include "Iso.h"
#include <algorithm>
#include <map>
namespace iso {
namespace fs = std::filesystem;
namespace {
using Aliases = std::map<std::string, unsigned>;
void identify(Entry &e, const std::wstring &name, Aliases &used) {
  if (name.size() > 103 || name.find_first_of(L"/\\:*?\"<>|") != name.npos)
    throw std::runtime_error("Name cannot be represented in Joliet");
  std::string ascii;
  for (wchar_t c : name) {
    if (c >= 0xd800 && c <= 0xdfff)
      throw std::runtime_error("Name is outside Joliet UCS-2");
    e.id[1].push_back(char(c >> 8));
    e.id[1].push_back(char(c));
    if (c >= 'a' && c <= 'z')
      c -= 32;
    if (ascii.size() < 28)
      ascii += ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
                c == '_')
                   ? char(c)
                   : '_';
  }
  if (name.size() >= 2 && name.compare(name.size() - 2, 2, L";1") == 0)
    e.id[1].append("\0;\0"
                   "1",
                   4);
  auto alias = ascii;
  // В каталоге имена только добавляются. Для каждой основы продолжаем
  // с первого ещё не проверенного номера, учитывая и явные имена с суффиксом.
  auto [base, inserted] = used.try_emplace(ascii, 1);
  if (!inserted) {
    do {
      auto suffix = "_" + std::to_string(base->second++);
      alias = ascii.substr(0, 28 - suffix.size()) + suffix;
    } while (!used.try_emplace(alias, 1).second);
  }
  e.id[0] = alias + (e.folder ? "" : ";1");
}
void add(Plan &p, Entry &parent, const fs::path &path,
         const WIN32_FIND_DATAW &m, Aliases &used) {
  if (m.dwFileAttributes &
      (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE))
    throw std::runtime_error("Unsupported ISO source entry");
  auto &e = p.entries.emplace_back();
  e.path = path;
  e.time = m.ftLastWriteTime;
  e.parent = &parent;
  e.folder = (m.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
  e.size = (uint64_t(m.nFileSizeHigh) << 32) | m.nFileSizeLow;
  identify(e, path.filename().wstring(), used);
  parent.children[0].push_back(&e);
  if (e.folder) {
    if (p.dirs[0].size() >= 65535)
      throw std::runtime_error("Too many ISO directories");
    p.dirs[0].push_back(&e);
  } else
    p.files.push_back(&e);
}
void scan(Plan &p, Entry &dir) {
  dir.lock = CabHandle(CreateFileW(
      dir.path.c_str(), FILE_READ_ATTRIBUTES,
      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  FILE_ATTRIBUTE_TAG_INFO info{};
  if (dir.lock.value == INVALID_HANDLE_VALUE ||
      !GetFileInformationByHandleEx(dir.lock.value, FileAttributeTagInfo, &info,
                                    sizeof(info)))
    CabinetError("Open ISO source directory");
  if ((info.FileAttributes &
       (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) !=
      FILE_ATTRIBUTE_DIRECTORY)
    throw std::runtime_error("ISO source directory changed");
  Aliases used;
  WIN32_FIND_DATAW m{};
  HANDLE h = FindFirstFileExW((dir.path / L"*").c_str(), FindExInfoBasic, &m,
                              FindExSearchNameMatch, nullptr, 0);
  if (h == INVALID_HANDLE_VALUE) {
    if (GetLastError() == ERROR_FILE_NOT_FOUND)
      return;
    CabinetError("List ISO source");
  }
  struct Search {
    HANDLE h;
    ~Search() { FindClose(h); }
  } search{h};
  do {
    if (wcscmp(m.cFileName, L".") && wcscmp(m.cFileName, L".."))
      add(p, dir, dir.path / m.cFileName, m, used);
  } while (FindNextFileW(h, &m));
  if (GetLastError() != ERROR_NO_MORE_FILES)
    CabinetError("Enumerate ISO source");
}
DWORD checked(uint64_t n) {
  if (n > MAXDWORD)
    throw std::runtime_error("ISO sector address overflow");
  return DWORD(n);
}
} // namespace
void Layout(const fs::path &source, Plan &p) {
  auto &root = p.entries.emplace_back();
  root.path = source;
  root.parent = &root;
  root.folder = true;
  WIN32_FILE_ATTRIBUTE_DATA meta{};
  if (!GetFileAttributesExW(source.c_str(), GetFileExInfoStandard, &meta))
    CabinetError("Inspect ISO source");
  root.time = meta.ftLastWriteTime;
  p.dirs[0].push_back(&root);
  if (meta.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
    for (size_t i = 0; i < p.dirs[0].size(); ++i)
      scan(p, *p.dirs[0][i]);
  } else {
    WIN32_FIND_DATAW m{};
    m.dwFileAttributes = meta.dwFileAttributes;
    m.nFileSizeLow = meta.nFileSizeLow;
    m.nFileSizeHigh = meta.nFileSizeHigh;
    m.ftLastWriteTime = meta.ftLastWriteTime;
    Aliases used;
    add(p, root, source, m, used);
  }
  std::sort(p.files.begin(), p.files.end(),
            [](auto a, auto b) { return a->path.native() < b->path.native(); });
  for (auto d : p.dirs[0])
    d->children[1] = d->children[0];
  uint64_t next = 19;
  for (int t = 0; t < 2; ++t) {
    auto &order = p.dirs[t];
    order.clear();
    order.push_back(&root);
    root.number[t] = 1;
    uint64_t bytes = 0;
    for (size_t i = 0; i < order.size(); ++i) {
      auto d = order[i];
      auto &v = d->children[t];
      std::sort(v.begin(), v.end(),
                [t](auto a, auto b) { return a->id[t] < b->id[t]; });
      for (auto e : v)
        if (e->folder) {
          order.push_back(e);
          e->number[t] = WORD(order.size());
        }
      size_t n = i ? d->id[t].size() : 1;
      bytes += 8 + n + (n & 1);
    }
    p.tableSize[t] = checked(bytes);
    for (int j = 0; j < 2; ++j) {
      p.tables[t][j] = checked(next);
      next += blocks(bytes);
    }
    for (auto d : order) {
      d->start[t] = checked(next);
      d->dirBytes[t] = Records(*d, t, nullptr);
      next += blocks(d->dirBytes[t]);
    }
  }
  for (auto f : p.files) {
    f->extent = checked(next);
    next += blocks(f->size);
  }
  p.sectors = checked(next);
}
} // namespace iso
