// Распаковка WIM через комплектную 7z.dll. Декодер проверяет ресурсы WIM,
// а очередь CAB параллельно записывает короткие файлы внутри рабочей папки.
#include "../Cabinet/FileProgress.h"
#include "../SingleStream/CodecStreams.h"
#include "Cabinet.h"
#include "Writers.h"
#include <algorithm>
#include <cstdio>
#include <map>

namespace {
// Передаём запись средних файлов в ограниченную очередь без остановки декодера.
constexpr UInt64 bufferLimit = 1u << 20;
constexpr size_t maxGroups = 65536;
using FileKey = std::pair<UInt64, UInt32>;
using Groups = std::map<FileKey, std::vector<UInt32>>;

struct WimProperty : PROPVARIANT {
  WimProperty(IInArchive *arc, UInt32 index, PROPID id) : PROPVARIANT{} {
    if (arc->GetProperty(index, id, this) != S_OK)
      throw std::runtime_error("Invalid WIM property");
  }
  ~WimProperty() {
    if (vt == VT_BSTR)
      SysFreeString(bstrVal);
  }
  WimProperty(const WimProperty &) = delete;
};

// Буфер ограничен на уровне одного элемента. Большие файлы идут сразу на диск.
class WimStream final : public ISequentialOutStream, public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_1(ISequentialOutStream)
  CabJob job{};
  CabHandle file;
  UInt64 remaining;

public:
  WimStream(CabinetDirectory &dir, CabMember member, UInt64 size,
            std::vector<std::wstring> aliases)
      : remaining(size) {
    job.member = std::move(member);
    job.aliases = std::move(aliases);
    if (size > bufferLimit)
      file = dir.create(job.member.name);
    else
      job.bytes.reserve(size_t(size));
  }
  STDMETHOD(Write)(const void *data, UInt32 size,
                   UInt32 *done) noexcept override {
    if (done)
      *done = 0;
    if (size > remaining)
      return E_FAIL;
    try {
      if (file.value != INVALID_HANDLE_VALUE)
        WriteCabBytes(file.value, data, size);
      else if (size) {
        auto p = static_cast<const BYTE *>(data);
        job.bytes.insert(job.bytes.end(), p, p + size);
      }
      remaining -= size;
      if (done)
        *done = size;
      return S_OK;
    } catch (...) {
      return E_FAIL;
    }
  }
  void finish(CabinetWriters &writers) {
    if (remaining)
      throw std::runtime_error("Truncated WIM file");
    if (file.value == INVALID_HANDLE_VALUE)
      writers.push(std::move(job));
    else
      FinishCabFile(file.value, job.member);
  }
};

class WimCallback final : public IArchiveExtractCallback, public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_2(IArchiveExtractCallback, IProgress)
  IInArchive *arc;
  // Номер inode может повторяться в разных редакциях с разными данными.
  std::map<FileKey, std::wstring> originals;
  const Groups &groups;
  CabinetDirectory dir;
  CabinetWriters &writers;
  CMyComPtr<ISequentialOutStream> owner;
  WimStream *current = nullptr;
  bool progress;
  UInt64 total = 0;
  unsigned last = 0;

public:
  std::exception_ptr error;
  WimCallback(IInArchive *a, HANDLE root, CabinetWriters &queue, bool show,
              const Groups &plan)
      : arc(a), groups(plan), dir(root), writers(queue), progress(show) {}
  STDMETHOD(SetTotal)(UInt64 n) noexcept override {
    total = n;
    return S_OK;
  }
  STDMETHOD(SetCompleted)(const UInt64 *n) noexcept override {
    if (progress && n && total) {
      unsigned value = unsigned(std::min(99.0, double(*n) * 100 / total));
      if (value > last) {
        last = value;
        printf("PROGRESS %u\n", value);
        fflush(stdout);
      }
    }
    return S_OK;
  }
  STDMETHOD(PrepareOperation)(Int32) noexcept override { return S_OK; }
  STDMETHOD(GetStream)(UInt32 i, ISequentialOutStream **out,
                       Int32) noexcept override {
    *out = nullptr;
    try {
      WimProperty path(arc, i, kpidPath), folder(arc, i, kpidIsDir);
      if (path.vt != VT_BSTR || !SysStringLen(path.bstrVal))
        return E_FAIL;
      CabMember m{};
      m.name.assign(path.bstrVal, SysStringLen(path.bstrVal));
      if (m.name.find(L'\0') != m.name.npos)
        return E_FAIL;
      if (folder.vt == VT_BOOL && folder.boolVal) {
        dir.ensureDirectory(m.name);
        return S_OK;
      }
      fileprogress::Current(m.name);
      WimProperty size(arc, i, kpidSize), modified(arc, i, kpidMTime),
          attr(arc, i, kpidAttrib);
      if (size.vt != VT_UI8)
        return E_FAIL;
      if (modified.vt == VT_FILETIME)
        m.modified = modified.filetime;
      if (attr.vt == VT_UI4)
        m.attr = WORD(attr.ulVal);
      std::vector<std::wstring> aliases;
      WimProperty links(arc, i, kpidLinks);
      if (links.vt == VT_UI4 && links.ulVal > 1) {
        WimProperty inode(arc, i, kpidINode), stream(arc, i, kpidStreamId);
        if (inode.vt == VT_UI8 && stream.vt == VT_UI4) {
          const auto key = std::make_pair(inode.uhVal.QuadPart, stream.ulVal);
          if (size.uhVal.QuadPart <= bufferLimit) {
            auto group = groups.find(key);
            if (group != groups.end()) {
              if (group->second.front() != i && i <= group->second.back())
                return S_OK;
              if (group->second.front() == i)
                for (auto index : group->second) {
                  if (index == i)
                    continue;
                  WimProperty alias(arc, index, kpidPath);
                  if (alias.vt != VT_BSTR || !SysStringLen(alias.bstrVal))
                    return E_FAIL;
                  aliases.emplace_back(alias.bstrVal,
                                       SysStringLen(alias.bstrVal));
                }
            }
          } else {
            auto first = originals.find(key);
            if (first != originals.end()) {
              if (dir.link(first->second, m.name))
                return S_OK;
            } else if (originals.size() < maxGroups) {
              originals.emplace(key, m.name);
            }
          }
        }
      }
      current = new WimStream(dir, std::move(m), size.uhVal.QuadPart,
                              std::move(aliases));
      owner = current;
      *out = current;
      (*out)->AddRef();
      return S_OK;
    } catch (...) {
      error = std::current_exception();
      return E_FAIL;
    }
  }
  STDMETHOD(SetOperationResult)(Int32 result) noexcept override {
    if (result != NArchive::NExtract::NOperationResult::kOK)
      return E_FAIL;
    try {
      if (current)
        current->finish(writers);
      owner.Release();
      current = nullptr;
      return S_OK;
    } catch (...) {
      error = std::current_exception();
      return E_FAIL;
    }
  }
};
} // namespace

// Возвращает false для специальных потоков до начала записи.
// Ошибка распаковки прерывает операцию без публикации неполного дерева.
bool DecodeWim(IInArchive *arc, HANDLE root, const CabinetOptions &options) {
  UInt32 count;
  if (arc->GetNumberOfItems(&count) != S_OK)
    return false;
  // Все имена короткого файла передаются одному писателю. Ссылки создаются
  // после закрытия оригинала, ожидание между потоками не требуется.
  Groups groups;
  size_t grouped = 0;
  for (UInt32 i = 0; i < count; ++i) {
    WimProperty attr(arc, i, kpidAttrib), alt(arc, i, kpidIsAltStream);
    if ((attr.vt == VT_UI4 && (attr.ulVal & FILE_ATTRIBUTE_REPARSE_POINT)) ||
        (alt.vt == VT_BOOL && alt.boolVal))
      return false;
    WimProperty links(arc, i, kpidLinks);
    if (links.vt != VT_UI4 || links.ulVal < 2)
      continue;
    WimProperty inode(arc, i, kpidINode), stream(arc, i, kpidStreamId),
        size(arc, i, kpidSize);
    if (inode.vt == VT_UI8 && stream.vt == VT_UI4 && size.vt == VT_UI8 &&
        size.uhVal.QuadPart <= bufferLimit) {
      FileKey key(inode.uhVal.QuadPart, stream.ulVal);
      if (grouped < maxGroups) {
        groups[key].push_back(i);
        ++grouped;
      }
    }
  }
  unsigned countWriters =
      options.workers
          ? options.workers
          : std::clamp(std::thread::hardware_concurrency() / 2, 1u, 6u);
  CabinetWriters writers(root, countWriters);
  auto *callback =
      new WimCallback(arc, root, writers, options.progress, groups);
  CMyComPtr<IArchiveExtractCallback> owner = callback;
  HRESULT result = arc->Extract(nullptr, UInt32(-1), 0, owner);
  writers.finish();
  if (callback->error)
    std::rethrow_exception(callback->error);
  if (result != S_OK)
    throw std::runtime_error("WIM extraction failed");
  return true;
}
