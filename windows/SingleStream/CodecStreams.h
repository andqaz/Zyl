// Адаптеры Win32-дескрипторов для ABI комплектной 7z.dll. Обработчик получает
// ровно один вход и один выход, без создания рабочего каталога или обхода
// архива.
#pragma once
#include "7zip/Archive/IArchive.h"
#include "7zip/PropID.h"
#include "Common/MyCom.h"
#include "PackProgress.h"
#include <cstdint>

class FileInput final : public IInStream, public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_2(IInStream, ISequentialInStream)
  HANDLE file;
  bool owned;
  // Только для проверенного файла, открытого без совместной записи.
  // SDK запрашивает EOF отдельным чтением после каждого короткого файла.
  UInt64 remaining;

public:
  explicit FileInput(HANDLE f, bool own = false, UInt64 size = UINT64_MAX)
      : file(f), owned(own), remaining(size) {}
  ~FileInput() {
    if (owned)
      CloseHandle(file);
  }
  STDMETHOD(Read)(void *p, UInt32 n, UInt32 *done) noexcept override {
    DWORD bytes = 0;
    if (remaining < n)
      n = UInt32(remaining);
    const bool ok = !n || ReadFile(file, p, n, &bytes, nullptr);
    if (ok && remaining != UINT64_MAX) {
      if (n && !bytes) {
        if (done)
          *done = 0;
        return HRESULT_FROM_WIN32(ERROR_HANDLE_EOF);
      }
      remaining -= bytes;
    }
    if (done)
      *done = bytes;
    return ok ? S_OK : HRESULT_FROM_WIN32(GetLastError());
  }
  STDMETHOD(Seek)(Int64 offset, UInt32 origin, UInt64 *pos) noexcept override {
    LARGE_INTEGER at, end;
    at.QuadPart = offset;
    if (!SetFilePointerEx(file, at, &end, origin))
      return HRESULT_FROM_WIN32(GetLastError());
    remaining = UINT64_MAX;
    if (pos)
      *pos = end.QuadPart;
    return S_OK;
  }
};
class FileOutput final : public IOutStream, public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_2(IOutStream, ISequentialOutStream)
  HANDLE file;

public:
  explicit FileOutput(HANDLE f) : file(f) {}
  STDMETHOD(Seek)(Int64 offset, UInt32 origin, UInt64 *pos) noexcept override {
    LARGE_INTEGER at{}, end{};
    at.QuadPart = offset;
    if (!SetFilePointerEx(file, at, &end, origin))
      return HRESULT_FROM_WIN32(GetLastError());
    if (pos)
      *pos = end.QuadPart;
    return S_OK;
  }
  STDMETHOD(SetSize)(UInt64 size) noexcept override {
    FILE_END_OF_FILE_INFO eof{};
    eof.EndOfFile.QuadPart = size;
    return SetFileInformationByHandle(file, FileEndOfFileInfo, &eof,
                                      sizeof(eof))
               ? S_OK
               : HRESULT_FROM_WIN32(GetLastError());
  }
  STDMETHOD(Write)(const void *p, UInt32 n, UInt32 *done) noexcept override {
    DWORD bytes = 0;
    bool ok = WriteFile(file, p, n, &bytes, nullptr);
    if (done)
      *done = bytes;
    return ok ? S_OK : HRESULT_FROM_WIN32(GetLastError());
  }
};
class ExtractOne final : public IArchiveExtractCallback, public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_1(IArchiveExtractCallback)
  ISequentialOutStream *dest;
  UInt32 requested;

public:
  Int32 result = -1;
  explicit ExtractOne(ISequentialOutStream *s, UInt32 index = 0)
      : dest(s), requested(index) {}
  STDMETHOD(SetTotal)(UInt64) noexcept override { return S_OK; }
  STDMETHOD(SetCompleted)(const UInt64 *) noexcept override { return S_OK; }
  STDMETHOD(PrepareOperation)(Int32) noexcept override { return S_OK; }
  STDMETHOD(SetOperationResult)(Int32 value) noexcept override {
    result = value;
    return S_OK;
  }
  STDMETHOD(GetStream)(UInt32 index, ISequentialOutStream **s,
                       Int32) noexcept override {
    if (index != requested)
      return E_INVALIDARG;
    dest->AddRef();
    *s = dest;
    return S_OK;
  }
};
class UpdateOne final : public IArchiveUpdateCallback, public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_1(IArchiveUpdateCallback)
  ISequentialInStream *src;
  UInt64 size;
  PackProgress report;

public:
  UpdateOne(ISequentialInStream *s, UInt64 n, bool progress)
      : src(s), size(n), report(progress, n) {}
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
  STDMETHOD(GetProperty)(UInt32, PROPID key, PROPVARIANT *p) noexcept override {
    p->vt = VT_EMPTY;
    if (key == kpidSize) {
      p->vt = VT_UI8;
      p->uhVal.QuadPart = size;
    }
    return S_OK;
  }
  STDMETHOD(GetStream)(UInt32, ISequentialInStream **s) noexcept override {
    src->AddRef();
    *s = src;
    return S_OK;
  }
};
