// Формирует записи ECMA-119 и дополнительный том Joliet. Обе копии числовых
// полей и порядок байтов таблиц путей записываются явно.
#include "Iso.h"
#include <algorithm>
#include <cstring>
namespace iso {
namespace {
void integer(BYTE *p, DWORD v, unsigned width, bool big) {
  for (unsigned i = 0; i < width; ++i)
    p[big ? width - 1 - i : i] = BYTE(v >> (8 * i));
}
void both(BYTE *p, DWORD v, unsigned width) {
  integer(p, v, width, false);
  integer(p + width, v, width, true);
}
void record(BYTE *p, BYTE length, const Entry &e, std::string_view name,
            DWORD loc, DWORD size, BYTE flags) {
  p[0] = length;
  both(p + 2, loc, 4);
  both(p + 10, size, 4);
  SYSTEMTIME t{};
  if (!FileTimeToSystemTime(&e.time, &t))
    throw std::runtime_error("Invalid ISO entry time");
  p[18] = BYTE(std::clamp<int>(t.wYear, 1900, 2155) - 1900);
  p[19] = BYTE(t.wMonth);
  p[20] = BYTE(t.wDay);
  p[21] = BYTE(t.wHour);
  p[22] = BYTE(t.wMinute);
  p[23] = BYTE(t.wSecond);
  p[25] = flags;
  both(p + 28, 1, 2);
  p[32] = BYTE(name.size());
  memcpy(p + 33, name.data(), name.size());
}
void descriptor(BYTE *p, const Plan &plan, int t) {
  p[0] = BYTE(t + 1);
  memcpy(p + 1, "CD001", 5);
  p[6] = 1;
  memset(p + 8, ' ', 64);
  if (t) {
    for (int i = 8; i < 72; i += 2)
      p[i] = 0;
    memcpy(p + 40, "\0Z\0Y\0L", 6);
    memcpy(p + 88, "%/E", 3);
  } else
    memcpy(p + 40, "ZYL", 3);
  both(p + 80, plan.sectors, 4);
  both(p + 120, 1, 2);
  both(p + 124, 1, 2);
  both(p + 128, sector, 2);
  both(p + 132, plan.tableSize[t], 4);
  integer(p + 140, plan.tables[t][0], 4, false);
  integer(p + 148, plan.tables[t][1], 4, true);
  auto &root = plan.entries.front();
  record(p + 156, 34, root, std::string_view("\0", 1), root.start[t],
         root.dirBytes[t], 2);
  for (auto i : {813, 830, 847, 864})
    memset(p + i, '0', 16);
  p[881] = 1;
}
} // namespace
DWORD Records(const Entry &dir, int t, BYTE *out) {
  uint64_t at = 0;
  auto add = [&](const Entry &e, std::string_view id, DWORD loc, DWORD bytes,
                 BYTE flags) {
    auto n = BYTE((34 + id.size()) & ~size_t(1));
    if (at % sector + n > sector)
      at = blocks(at) * sector;
    if (out)
      record(out + at, n, e, id, loc, bytes, flags);
    at += n;
  };
  add(dir, std::string_view("\0", 1), dir.start[t], dir.dirBytes[t], 2);
  auto &parent = *dir.parent;
  add(parent, std::string_view("\1", 1), parent.start[t], parent.dirBytes[t],
      2);
  for (auto e : dir.children[t]) {
    if (e->folder) {
      add(*e, e->id[t], e->start[t], e->dirBytes[t], 2);
      continue;
    }
    DWORD loc = e->extent;
    auto left = e->size;
    while (left > maxExtent) {
      add(*e, e->id[t], loc, maxExtent, 128);
      loc += maxExtent / sector;
      left -= maxExtent;
    }
    add(*e, e->id[t], loc, DWORD(left), 0);
  }
  auto size = blocks(at) * sector;
  if (size > MAXDWORD)
    throw std::runtime_error("ISO directory too large");
  return DWORD(size);
}
void WriteMetadata(const Plan &plan, HANDLE file) {
  CabHandle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
  if (!event.value)
    CabinetError("Create ISO write event");
  std::vector<BYTE> data(19 * sector);
  for (int t = 0; t < 2; ++t)
    descriptor(data.data() + (16 + t) * sector, plan, t);
  memcpy(data.data() + 18 * sector, "\377CD001\1", 7);
  WriteAt(file, event.value, 0, data.data(), DWORD(data.size()));
  for (int t = 0; t < 2; ++t) {
    for (int j = 0; j < 2; ++j) {
      data.assign(size_t(blocks(plan.tableSize[t]) * sector), 0);
      auto p = data.data();
      for (auto d : plan.dirs[t]) {
        auto id = d->number[t] == 1 ? std::string_view("\0", 1)
                                    : std::string_view(d->id[t]);
        p[0] = BYTE(id.size());
        integer(p + 2, d->start[t], 4, j != 0);
        integer(p + 6, d->parent->number[t], 2, j != 0);
        memcpy(p + 8, id.data(), id.size());
        p += 8 + id.size() + (id.size() % 2);
      }
      WriteAt(file, event.value, uint64_t(plan.tables[t][j]) * sector,
              data.data(), DWORD(data.size()));
    }
    for (auto d : plan.dirs[t]) {
      data.assign(d->dirBytes[t], 0);
      Records(*d, t, data.data());
      WriteAt(file, event.value, uint64_t(d->start[t]) * sector, data.data(),
              DWORD(data.size()));
    }
  }
}
} // namespace iso
