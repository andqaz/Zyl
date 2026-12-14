// Передаёт каталог напрямую обработчику 7z.dll. Сохраняет относительные
// имена, атрибуты и время изменения. Дескриптор живёт до Release потока.
#include "SevenPlan.h"
#include "../Cabinet/FileProgress.h"
#include "CodecStreams.h"
#include "SevenInput.h"
#include "SevenReadAhead.h"
#include "SingleStream.h"
#include <algorithm>
#include <cwchar>
#include <memory>
#include <system_error>
namespace fs = std::filesystem;

bool SevenPlan::prepare(const fs::path &source, const fs::path &target) {
  root = fs::canonical(source);
  if (!fs::is_directory(root))
    return false;
  auto parent = fs::canonical(fs::absolute(target).parent_path());
  for (;;) {
    if (fs::equivalent(parent, root))
      throw std::runtime_error("Save archive outside the input");
    if (parent == parent.root_path())
      break;
    parent = parent.parent_path();
  }
  // Размер и время уже есть в результате перечисления. Повторно открывать
  // каждый файл только для запроса метаданных особенно дорого на сетевом диске.
  std::vector<fs::path> pending(1);
  while (!pending.empty()) {
    auto dir = std::move(pending.back());
    pending.pop_back();
    const auto firstChild = pending.size();
    WIN32_FIND_DATAW data{};
    HANDLE raw = FindFirstFileExW((root / dir / L"*").c_str(), FindExInfoBasic,
                                  &data, FindExSearchNameMatch, nullptr, 0);
    if (raw == INVALID_HANDLE_VALUE) {
      if (GetLastError() == ERROR_FILE_NOT_FOUND)
        continue;
      return false;
    }
    std::unique_ptr<void, decltype(&FindClose)> search(raw, FindClose);
    do {
      if (!wcscmp(data.cFileName, L".") || !wcscmp(data.cFileName, L".."))
        continue;
      if (data.dwFileAttributes &
          (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE))
        return false;
      auto name = dir / data.cFileName;
      if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        pending.push_back(name);
      const auto size = (UInt64(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
      entries.push_back(
          {name.wstring(), data.dwFileAttributes, data.ftLastWriteTime, size});
      bytes += size;
      if (entries.size() >= UINT32_MAX)
        return false;
    } while (FindNextFileW(raw, &data));
    if (GetLastError() != ERROR_NO_MORE_FILES)
      return false;
    // Стек должен обходить соседние папки в порядке их перечисления.
    // На NTFS он обычно совпадает с порядком имён в солидном блоке SDK.
    std::reverse(pending.begin() + firstChild, pending.end());
  }
  return bytes != 0;
}

namespace {
// SDK может запросить одну запись повторно или изменить порядок чтения.
class PlanStream final : public ISequentialInStream, public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_1(ISequentialInStream)
  const BYTE *memory = nullptr;
  UInt64 remaining;
  DWORD index = 0;
  bool started = false;
  SevenInput *pipe = nullptr;
  std::shared_ptr<std::vector<BYTE>> batch;

public:
  explicit PlanStream(const std::vector<BYTE> &data)
      : memory(data.data()), remaining(data.size()) {}
  PlanStream(SevenInput &input, DWORD i, UInt64 size)
      : remaining(size), index(i), pipe(&input) {
    if (size) {
      size_t offset = 0;
      batch = input.take(i, offset);
      if (batch)
        memory = batch->data() + offset;
    }
  }
  STDMETHOD(Read)(void *out, UInt32 size, UInt32 *done) noexcept override {
    if (done)
      *done = 0;
    const auto n = UInt32(std::min<UInt64>(remaining, size));
    if (!n)
      return S_OK;
    if (memory) {
      memcpy(out, memory, n);
      memory += n;
    } else {
      try {
        if (!pipe->read(index, out, n, !started, n == remaining))
          return E_FAIL;
        started = true;
      } catch (const std::exception &) {
        return E_FAIL;
      }
    }
    remaining -= n;
    if (done)
      *done = n;
    return S_OK;
  }
};
// Обработчик запрашивает свойства и содержимое в собственном порядке.
class DirectoryUpdate final : public IArchiveUpdateCallback,
                              public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_1(IArchiveUpdateCallback)
  const SevenPlan &plan;
  PackProgress report;
  SevenReadAhead ahead;
  SevenInput channel;

public:
  explicit DirectoryUpdate(const SevenPlan &p, bool progress, bool grouped)
      : plan(p), report(progress, p.bytes), ahead(p), channel(p, grouped) {}
  STDMETHOD(SetTotal)(UInt64) noexcept override { return S_OK; }
  STDMETHOD(SetCompleted)(const UInt64 *n) noexcept override {
    if (n)
      report.update(*n);
    return S_OK;
  }
  STDMETHOD(SetOperationResult)(Int32 result) noexcept override {
    return result == 0 ? S_OK : E_FAIL;
  }
  STDMETHOD(GetUpdateItemInfo)(UInt32, Int32 *data, Int32 *props,
                               UInt32 *index) noexcept override {
    if (data)
      *data = 1;
    if (props)
      *props = 1;
    if (index)
      *index = ~UInt32(0);
    return S_OK;
  }
  STDMETHOD(GetProperty)(UInt32 i, PROPID key,
                         PROPVARIANT *p) noexcept override {
    if (i >= plan.entries.size())
      return E_INVALIDARG;
    i = channel.source(i);
    const auto &item = plan.entries[i];
    p->vt = VT_EMPTY;
    switch (key) {
    case kpidPath:
      p->vt = VT_BSTR;
      p->bstrVal = SysAllocString(item.name.c_str());
      if (!p->bstrVal)
        return E_OUTOFMEMORY;
      break;
    case kpidIsDir:
      p->vt = VT_BOOL;
      p->boolVal = item.attributes & FILE_ATTRIBUTE_DIRECTORY ? VARIANT_TRUE
                                                              : VARIANT_FALSE;
      break;
    case kpidSize:
      p->vt = VT_UI8;
      p->uhVal.QuadPart = item.size;
      break;
    case kpidAttrib:
      p->vt = VT_UI4;
      p->ulVal = item.attributes;
      break;
    case kpidMTime:
      p->vt = VT_FILETIME;
      p->filetime = item.modified;
      break;
    }
    return S_OK;
  }
  STDMETHOD(GetStream)(UInt32 i,
                       ISequentialInStream **stream) noexcept override {
    *stream = nullptr;
    if (i >= plan.entries.size())
      return E_INVALIDARG;
    i = channel.source(i);
    const auto &item = plan.entries[i];
    if (item.attributes & FILE_ATTRIBUTE_DIRECTORY)
      return S_OK;
    try {
      fileprogress::Current(item.name);
      if (plan.demand || !plan.contents.empty()) {
        auto input = plan.demand ? new PlanStream(channel, i, item.size)
                                 : new PlanStream(plan.contents.at(i));
        *stream = static_cast<ISequentialInStream *>(input);
        (*stream)->AddRef();
        return S_OK;
      }
      if (auto prepared = ahead.take(i)) {
        *stream = prepared;
        return S_OK;
      }
      HANDLE file = CreateFileW(
          (plan.root / item.name).c_str(), GENERIC_READ, FILE_SHARE_READ,
          nullptr, OPEN_EXISTING,
          FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
      if (file == INVALID_HANDLE_VALUE)
        return HRESULT_FROM_WIN32(GetLastError());
      BY_HANDLE_FILE_INFORMATION info{};
      if (!GetFileInformationByHandle(file, &info) ||
          (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
          ((UInt64(info.nFileSizeHigh) << 32) | info.nFileSizeLow) !=
              item.size ||
          CompareFileTime(&info.ftLastWriteTime, &item.modified)) {
        CloseHandle(file);
        return E_FAIL;
      }
      auto input = new (std::nothrow) FileInput(file, true, item.size);
      if (!input) {
        CloseHandle(file);
        return E_OUTOFMEMORY;
      }
      static_cast<ISequentialInStream *>(input)->AddRef();
      *stream = input;
      return S_OK;
    } catch (...) {
      return E_FAIL;
    }
  }
};
void check(HRESULT hr) {
  if (hr != S_OK)
    throw std::system_error(hr, std::system_category(), "7z pack");
}
} // namespace

void SevenPlan::write(HMODULE library, HANDLE output, bool progress) const {
  using Create = HRESULT(WINAPI *)(const GUID *, const GUID *, void **);
  auto create =
      reinterpret_cast<Create>(GetProcAddress(library, "CreateObject"));
  if (!create)
    throw std::runtime_error("Missing 7-Zip archive factory");
  GUID cls = {0x23170f69, 0x40c1, 0x278a, {0x10, 0, 0, 1, 0x10, 7, 0, 0}};
  CMyComPtr<IOutArchive> arc;
  check(create(&cls, &IID_IOutArchive, reinterpret_cast<void **>(&arc)));
  CMyComPtr<ISetProperties> props;
  check(arc.QueryInterface(IID_ISetProperties, &props));
  const wchar_t *names[] = {L"x", L"mt", L"0", L"s", L"f", L"zylorder"};
  PROPVARIANT values[6]{};
  values[0].vt = values[1].vt = VT_UI4;
  values[0].ulVal = 1;
  // Короткий план в памяти не требует множества мелких независимых блоков.
  // Словарь в 1 МиБ сохраняет совпадения даже при ограниченной маске CPU.
  const DWORD planned = !contents.empty()
                            ? std::min<DWORD>(4, FastThreads(bytes, 512 << 10))
                            : FastThreads(bytes, 512 << 10);
  // При последовательном входе декодер уже держит словарь. Ограничиваем
  // число одновременных блоков LZMA2, оставляя ему часть памяти.
  const DWORD limit = sequential ? (bytes <= (64ull << 20) ? 2 : 4) : 8;
  values[1].ulVal =
      AvailableThreads(demand ? std::min<DWORD>(planned, limit) : planned);
  const bool largePlan = demand && bytes > (64ull << 20);
  const bool limited = sequential && AvailableThreads(3) <= 2;
  // Для одного solid-блока не оплачиваем второй словарь и границы
  // параллельных участков. На длинном потоке два ядра делят кодирование.
  if (limited && !largePlan)
    values[1].ulVal = 1;
  values[2].vt = values[3].vt = VT_BSTR;
  // У крупных файлов на двух ядрах сохраняем словарь штатного упаковщика.
  // Дробление на блоки по 512 КиБ ухудшает сжатие при малом параллелизме.
  const bool longMembers =
      demand && values[1].ulVal <= 2 &&
      std::any_of(entries.begin(), entries.end(),
                  [](const SevenEntry &e) { return e.size > (8ull << 20); });
  const wchar_t *method = L"LZMA2:d=1m";
  // Два коротких участка ограничивают одновременно живущие буферы.
  // На одном доступном ядре оставляем непрерывный блок без новых границ.
  const bool grouped = sequential && largePlan && entries.size() >= 4096;
  if (grouped)
    method = L"LZMA2:d=2m:c=8m:pb=0:fb=32:mc=6";
  else if (limited && largePlan && values[1].ulVal == 2)
    method = L"LZMA2:d=2m:c=8m:pb=0:fb=64";
  else if (largePlan)
    method = L"LZMA2:d=2m";
  else if (planned > 4 && !longMembers && !sequential)
    method = L"LZMA2:d=512k:c=512k";
  values[2].bstrVal = SysAllocString(method);
  values[3].bstrVal = SysAllocString(L"64m");
  values[4].vt = VT_BOOL;
  values[4].boolVal = VARIANT_FALSE;
  values[5].vt = VT_BOOL;
  values[5].boolVal = VARIANT_TRUE;
  auto status = values[2].bstrVal && values[3].bstrVal
                    ? props->SetProperties(names, values, grouped ? 6 : 5)
                    : E_OUTOFMEMORY;
  SysFreeString(values[2].bstrVal);
  SysFreeString(values[3].bstrVal);
  check(status);
  CMyComPtr<IOutStream> out = new FileOutput(output);
  CMyComPtr<IArchiveUpdateCallback> update =
      new DirectoryUpdate(*this, progress, grouped);
  check(arc->UpdateItems(out, UInt32(entries.size()), update));
}
