// Передаёт XZ, BZip2, gzip и декодирование Zstandard комплектной 7z.dll.
// Проверяются отдельно результат вызова и статус данных (CRC, обрыв потока).
#include "Common/MyInitGuid.h"

#include "CodecStreams.h"
#include "SingleStream.h"
#include <stdexcept>
#include <system_error>

static void Check(HRESULT status) {
  if (status != S_OK)
    throw std::system_error(status, std::system_category(), "7-Zip stream");
}
void SevenZipStream(HMODULE library, unsigned char format, bool encode,
                    int level, HANDLE in, HANDLE out, unsigned long long size) {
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
    const wchar_t *names[] = {L"x", L"mt", format == 2 ? L"d" : L"s"};
    PROPVARIANT values[3] = {};
    for (auto &v : values)
      v.vt = VT_UI4;
    values[0].ulVal = level;
    values[1].ulVal = blocks ? 4 : 2;
    // Размер в виде строки с единицей измерения: числовое d обработчик
    // 7-Zip трактует как логарифм размера словаря.
    values[2].vt = VT_BSTR;
    values[2].bstrVal = SysAllocString(format == 2 ? L"250k" : L"2m");
    if (!values[2].bstrVal)
      throw std::bad_alloc();
    HRESULT configured = props->SetProperties(names, values, blocks ? 3 : 2);
    SysFreeString(values[2].bstrVal);
    Check(configured);
    CMyComPtr<IArchiveUpdateCallback> update = new UpdateOne(input, size);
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
