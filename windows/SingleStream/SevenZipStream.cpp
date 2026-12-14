// Передаёт XZ, BZip2, gzip и декодирование Zstandard комплектной 7z.dll.
// Проверяются отдельно результат вызова и статус данных (CRC, обрыв потока).
#include "Common/MyInitGuid.h"

#include "CodecStreams.h"
#include "SingleStream.h"
#include <algorithm>
#include <stdexcept>
#include <system_error>

DWORD AvailableThreads(DWORD requested) {
  DWORD_PTR allowed{}, system{};
  if (!GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system) || !allowed)
    return requested;
  DWORD count = 0;
  while (allowed) {
    allowed &= allowed - 1;
    ++count;
  }
  return std::min(count, requested);
}

DWORD FastThreads(UInt64 size, DWORD chunk) {
  if (!size)
    return 1;
  MEMORYSTATUSEX memory{sizeof(memory)};
  const DWORD budget =
      GlobalMemoryStatusEx(&memory)
          ? DWORD(std::clamp<UInt64>(memory.ullAvailPhys >> 27, 1, 24))
          : 4;
  const DWORD cpus = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
  const DWORD chunks = DWORD(std::min<UInt64>(24, 1 + (size - 1) / chunk));
  return std::max<DWORD>(1, std::min({budget, cpus, chunks}));
}

static void Check(HRESULT status) {
  if (status != S_OK)
    throw std::system_error(status, std::system_category(), "7-Zip stream");
}
void SevenZipStream(HMODULE library, unsigned char format, bool encode,
                    int level, HANDLE in, HANDLE out, unsigned long long size,
                    bool progress) {
  using Create = HRESULT(WINAPI *)(const GUID *, const GUID *, void **);
  auto create =
      reinterpret_cast<Create>(GetProcAddress(library, "CreateObject"));
  if (!create)
    throw std::runtime_error("Missing 7-Zip archive factory");
  GUID cls = {0x23170f69, 0x40c1, 0x278a, {0x10, 0, 0, 1, 0x10, format, 0, 0}};
  CMyComPtr<IInStream> input = new FileInput(in);
  CMyComPtr<ISequentialOutStream> output = new FileOutput(out);
  if (encode) {
    CMyComPtr<IOutArchive> arc;
    Check(create(&cls, &IID_IOutArchive, reinterpret_cast<void **>(&arc)));
    CMyComPtr<ISetProperties> props;
    Check(arc.QueryInterface(IID_ISetProperties, &props));
    const bool blocks =
        level == 1 && size >= 2u << 20 && (format == 2 || format == 0x0c);
    const wchar_t *names[] = {L"x", L"mt", format == 2 ? L"d" : L"s", L"0"};
    PROPVARIANT values[4] = {};
    for (auto &v : values)
      v.vt = VT_UI4;
    values[0].ulVal = level;
    // Число кодировщиков ограничено также объёмом входа и свободной памятью.
    const DWORD threads =
        blocks ? FastThreads(size, format == 2 ? 100000 : 512 << 10) : 2;
    values[1].ulVal = AvailableThreads(threads);
    // Короткие входы BZip2 разбиваем мельче, чтобы последняя волна блоков
    // не оставляла без работы большую часть ядер. На длинных сохраняем словарь.
    const bool smallBzip = size < UInt64(threads) * 3 * 200000;
    const bool parallelXZ = blocks && format == 0x0c && threads > 4;
    const wchar_t *block = format == 2 ? (smallBzip ? L"100000b" : L"200000b")
                                       : (parallelXZ ? L"512k" : L"2m");
    // Числовое d 7-Zip трактует как логарифм размера словаря.
    values[2].vt = values[3].vt = VT_BSTR;
    values[2].bstrVal = blocks ? SysAllocString(block) : nullptr;
    values[3].bstrVal = parallelXZ ? SysAllocString(L"LZMA2:d=256k") : nullptr;
    const bool allocated =
        (!blocks || values[2].bstrVal) && (!parallelXZ || values[3].bstrVal);
    HRESULT configured = allocated ? props->SetProperties(names, values,
                                                          parallelXZ ? 4
                                                          : blocks   ? 3
                                                                     : 2)
                                   : E_OUTOFMEMORY;
    SysFreeString(values[2].bstrVal);
    SysFreeString(values[3].bstrVal);
    Check(configured);
    CMyComPtr<IArchiveUpdateCallback> update =
        new UpdateOne(input, size, progress);
    Check(arc->UpdateItems(output, 1, update));
  } else {
    CMyComPtr<IInArchive> arc;
    Check(create(&cls, &IID_IInArchive, reinterpret_cast<void **>(&arc)));
    if (format == 0x0c) {
      CMyComPtr<ISetProperties> props;
      Check(arc.QueryInterface(IID_ISetProperties, &props));
      const wchar_t *name = L"mt";
      PROPVARIANT value = {};
      value.vt = VT_UI4;
      value.ulVal = size >= (1u << 20) ? 2 : 1;
      Check(props->SetProperties(&name, &value, 1));
    }
    const UInt64 offset = 0;
    Check(arc->Open(input, &offset, nullptr));
    auto cb = new ExtractOne(output);
    CMyComPtr<IArchiveExtractCallback> extract = cb;
    Check(arc->Extract(nullptr, ~UInt32(0), 0, extract));
    if (cb->result != 0)
      throw std::runtime_error("Invalid or incomplete compressed stream");
    Check(arc->Close());
  }
}
