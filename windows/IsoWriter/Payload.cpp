// Работники независимо читают соседние файлы в ограниченный буфер и записывают
// целые сектора по заранее назначенным смещениям. Первую ошибку получает
// владелец образа.
#include "../Cabinet/FileProgress.h"
#include "Iso.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <thread>
#include <winternl.h>
namespace iso {
void WriteAt(HANDLE file, HANDLE event, uint64_t at, const BYTE *data,
             DWORD size) {
  OVERLAPPED op{};
  op.hEvent = event;
  op.Offset = DWORD(at);
  op.OffsetHigh = DWORD(at >> 32);
  DWORD wrote = 0;
  if (!WriteFile(file, data, size, nullptr, &op) &&
      GetLastError() != ERROR_IO_PENDING)
    CabinetError("Write ISO block");
  if (!GetOverlappedResult(file, &op, &wrote, TRUE) || wrote != size)
    throw std::runtime_error("Incomplete ISO write");
}
namespace {
constexpr DWORD capacity = 192 * 1024;
constexpr unsigned defaultWorkers = 12;

// Родитель уже открыт и проверен при обходе дерева. Относительное открытие
// исключает повторный проход по предкам для каждого мелкого файла.
CabHandle openSource(const Entry &entry) {
  HANDLE parent = entry.parent->lock.value;
  if (parent == INVALID_HANDLE_VALUE) {
    // При упаковке отдельного файла корень ISO синтетический.
    CabHandle single(CreateFileW(entry.path.c_str(), GENERIC_READ,
                                 FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (single.value == INVALID_HANDLE_VALUE)
      CabinetError("Open ISO input");
    return single;
  }
  const auto &path = entry.path.native();
  auto name = std::wstring_view(path).substr(path.find_last_of(L"/\\") + 1);
  auto bytes = USHORT(name.size() * sizeof(wchar_t));
  UNICODE_STRING component{bytes, bytes, const_cast<wchar_t *>(name.data())};
  OBJECT_ATTRIBUTES attributes;
  InitializeObjectAttributes(&attributes, &component, 0, parent, nullptr);
  IO_STATUS_BLOCK io{};
  HANDLE handle;
  auto status = NtCreateFile(
      &handle, FILE_READ_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &attributes,
      &io, nullptr, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN,
      FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT |
          FILE_OPEN_REPARSE_POINT,
      nullptr, 0);
  if (status < 0) {
    SetLastError(RtlNtStatusToDosError(status));
    CabinetError("Open ISO input in directory");
  }
  return CabHandle(handle);
}

struct Progress {
  std::mutex lock;
  uint64_t completed, total;
  unsigned last = 0;

  void add(DWORD count) {
    std::lock_guard guard(lock);
    completed += count;
    auto pct = unsigned(completed * 99 / total);
    if (pct > last) {
      printf("PROGRESS %u\n", pct);
      fflush(stdout);
      last = pct;
    }
  }
};

struct Batch {
  Progress *progress;
  HANDLE out;
  CabHandle event;
  std::vector<BYTE> bytes;
  DWORD used = 0;
  uint64_t at = 0;
  Batch(HANDLE file, Progress *report)
      : progress(report), out(file),
        event(CreateEventW(nullptr, TRUE, FALSE, nullptr)), bytes(capacity) {
    if (!event.value)
      CabinetError("Create ISO worker event");
  }
  void flush() {
    if (used) {
      WriteAt(out, event.value, at, bytes.data(), used);
      if (progress)
        progress->add(used);
      at += used;
      used = 0;
    }
  }
  void append(const Entry &e) {
    fileprogress::Current(e.path.native());
    CabHandle f = openSource(e);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(f.value, &info))
      CabinetError("Inspect ISO input");
    if (info.dwFileAttributes &
            (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT) ||
        ((uint64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow) != e.size)
      throw std::runtime_error("ISO source changed during creation");
    for (auto left = e.size; left;) {
      DWORD n = DWORD(std::min<uint64_t>(capacity - used, left)), got = 0;
      if (!ReadFile(f.value, bytes.data() + used, n, &got, nullptr) || got != n)
        throw std::runtime_error("Incomplete ISO input");
      used += n;
      left -= n;
      if (used == capacity)
        flush();
    }
    DWORD pad = (sector - used % sector) % sector;
    memset(bytes.data() + used, 0, pad);
    used += pad;
    if (used == capacity)
      flush();
  }
};
} // namespace
void WritePayload(const Plan &plan, HANDLE file, unsigned workers,
                  bool progress) {
  if (plan.files.empty())
    return;
  constexpr unsigned batchFiles = 8;
  unsigned threads = unsigned(
      std::min<size_t>(workers ? workers : defaultWorkers,
                       (plan.files.size() + batchFiles - 1) / batchFiles));
  std::atomic_size_t next{0};
  std::atomic_bool failed{false};
  std::mutex lock;
  std::exception_ptr error;
  Progress report{{},
                  uint64_t(plan.files.front()->extent) * sector,
                  uint64_t(plan.sectors) * sector};
  auto worker = [&] {
    try {
      Batch batch(file, progress ? &report : nullptr);
      while (!failed) {
        auto first = next.fetch_add(batchFiles);
        if (first >= plan.files.size())
          break;
        auto end = std::min(first + batchFiles, plan.files.size());
        batch.at = uint64_t(plan.files[first]->extent) * sector;
        for (auto i = first; i < end; ++i)
          batch.append(*plan.files[i]);
        batch.flush();
      }
    } catch (...) {
      failed = true;
      std::lock_guard guard(lock);
      if (!error)
        error = std::current_exception();
    }
  };
  std::vector<std::thread> active;
  try {
    for (unsigned i = 1; i < threads; ++i)
      active.emplace_back(worker);
    worker();
  } catch (...) {
    failed = true;
    for (auto &t : active)
      t.join();
    throw;
  }
  for (auto &t : active)
    t.join();
  if (error)
    std::rethrow_exception(error);
}
} // namespace iso
