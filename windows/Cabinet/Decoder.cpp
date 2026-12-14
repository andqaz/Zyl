// Однопроходная распаковка CAB средствами FDI. Хранит только текущий член,
// небольшой буфер входа и ограниченную очередь готовых к записи файлов.
#include "../Cabinet/FileProgress.h"
#include "Cabinet.h"
#include "Writers.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <fdi.h>

uint64_t CabinetTotalBytes(HANDLE input, unsigned files);
struct Session {
  HANDLE archive;
  CabinetDirectory output;
  CabinetWriters writers;
  bool parallel, progress;
  uint64_t total, decoded = 0;
  unsigned completed = 0, done = 0;
  int last = -1;
  CabJob job;
  CabHandle file;
  std::exception_ptr error;
  Session(HANDLE input, HANDLE root, unsigned workers, bool report,
          uint64_t bytes)
      : archive(input), output(root), writers(root, workers),
        parallel(workers != 0), progress(report), total(bytes) {}
};
static thread_local Session *active;
static FNALLOC(allocate) { return malloc(cb); }
static FNFREE(release) { free(pv); }
static FNOPEN(openInput) {
  if (strcmp(pszFile, "z.cab"))
    return -1;
  // ReOpenFile даёт каждому дескриптору FDI собственную позицию чтения.
  return reinterpret_cast<INT_PTR>(ReOpenFile(active->archive, GENERIC_READ,
                                              FILE_SHARE_READ,
                                              FILE_FLAG_SEQUENTIAL_SCAN));
}
static FNREAD(readInput) {
  DWORD n;
  return ReadFile((HANDLE)hf, pv, cb, &n, nullptr) ? n : UINT(-1);
}
static FNCLOSE(closeInput) {
  return hf == 1 || CloseHandle((HANDLE)hf) ? 0 : -1;
}
static FNSEEK(seekInput) {
  return (long)SetFilePointer((HANDLE)hf, dist, nullptr, seektype);
}

static FNWRITE(writeOutput) {
  auto &s = *active;
  try {
    if (cb > s.job.member.size - s.done)
      throw std::runtime_error("Invalid CAB file size");
    if (s.file.value != INVALID_HANDLE_VALUE)
      WriteCabBytes(s.file.value, pv, cb);
    else
      memcpy(s.job.bytes.data() + s.done, pv, cb);
    s.done += cb;
    if (s.progress && s.total) {
      s.decoded += cb;
      int pct = int(99 * s.decoded / s.total);
      if (pct != s.last) {
        printf("PROGRESS %d\n", pct);
        fflush(stdout);
        s.last = pct;
      }
    }
    return cb;
  } catch (...) {
    s.error = std::current_exception();
    return UINT(-1);
  }
}

static std::wstring memberName(const char *text, WORD attr) {
  UINT page = attr & 0x80 ? CP_UTF8 : CP_ACP;
  int n = MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
  if (!n)
    CabinetError("Decode CAB filename");
  std::wstring name(n, L'\0');
  if (!MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, text, -1, name.data(),
                           n))
    CabinetError("Decode CAB filename");
  name.pop_back();
  std::replace(name.begin(), name.end(), L'/', L'\\');
  return name;
}

static FNFDINOTIFY(onFile) {
  auto &s = *active;
  try {
    switch (fdint) {
    case fdintCOPY_FILE:
      s.job = {};
      s.job.member = {memberName(pfdin->psz1, pfdin->attribs), DWORD(pfdin->cb),
                      pfdin->date, pfdin->time, pfdin->attribs};
      fileprogress::Current(s.job.member.name);
      s.done = 0;
      if (s.parallel && s.job.member.size <= (1u << 20))
        s.job.bytes.resize(s.job.member.size);
      else
        s.file = s.output.create(s.job.member.name);
      return 1;
    case fdintCLOSE_FILE_INFO:
      if (s.done != s.job.member.size)
        throw std::runtime_error("Incomplete CAB member");
      if (s.file.value != INVALID_HANDLE_VALUE) {
        FinishCabFile(s.file.value, s.job.member);
        s.file = CabHandle{};
      } else
        s.writers.push(std::move(s.job));
      ++s.completed;
      return TRUE;
    case fdintNEXT_CABINET:
    case fdintPARTIAL_FILE:
      throw std::runtime_error("Incomplete cabinet set");
    default:
      return 0;
    }
  } catch (...) {
    s.error = std::current_exception();
    return -1;
  }
}

// Возвращает false для наборов томов, которые обслуживает полное ядро.
bool DecodeCabinet(HANDLE input, HANDLE root, const CabinetOptions &o) {
  ERF erf{};
  HFDI fdi = FDICreate(allocate, release, openInput, readInput, writeOutput,
                       closeInput, seekInput, cpuUNKNOWN, &erf);
  if (!fdi)
    throw std::runtime_error("Cannot initialize cabinet decoder");
  struct Guard {
    HFDI f;
    ~Guard() {
      active = nullptr;
      FDIDestroy(f);
    }
  } guard{fdi};
  FDICABINETINFO info{};
  if (!FDIIsCabinet(fdi, (INT_PTR)input, &info) || info.hasprev || info.hasnext)
    return false;
  unsigned limit =
      o.workers ? o.workers : std::max(1u, std::thread::hardware_concurrency());
  Session s(input, root, std::min(5u, limit - 1), o.progress,
            o.progress ? CabinetTotalBytes(input, info.cFiles) : 0);
  active = &s;
  char name[] = "z.cab", folder[] = "";
  BOOL ok = FDICopy(fdi, name, folder, 0, onFile, nullptr, nullptr);
  if (s.error)
    std::rethrow_exception(s.error);
  if (!ok || s.completed != info.cFiles)
    throw std::runtime_error("CAB decoding failed (" +
                             std::to_string(erf.erfOper) + ")");
  s.writers.finish();
  return true;
}
