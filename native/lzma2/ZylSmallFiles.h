// Пакет независимых потоков LZMA2 для macOS на Apple Silicon.
// Чтение через CFolderInStream и запись базы 7z остаются на вызывающем потоке.
// Рабочие очереди получают только собственные буферы и отдельные кодировщики.
#pragma once
#include <dispatch/dispatch.h>
#include <malloc/malloc.h>
#include <new>
#include "../../Common/StreamObjects.h"
#include "../../Common/StreamUtils.h"

namespace NArchive {
namespace N7z {

class CZylSmallFiles
{
  enum { kLanes = 4, kBatch = 24 };
  struct CItem
  {
    CMyComPtr2_Create<ISequentialInStream, CFolderInStream> Stream;
    CMyComPtr2_Create<ISequentialOutStream, CDynBufSeqOutStream> Output;
    CByteBuffer Data;
    size_t Size;
    HRESULT Result;

    HRESULT Encode(CEncoder &encoder)
    {
      const UInt64 limit = kLimit;
      CMyComPtr2_Create<IInStream, CBufInStream> input;
      input->Init(Data, Size);
      Output->Init();
      CRecordVector<UInt64> sizes;
      CFolder folder;
      RINOK(encoder.Encode1(
          #ifdef Z7_EXTERNAL_CODECS
          NULL,
          #endif
          input.Interface(), &limit, Size,
          folder, Output, sizes, NULL))
      return input->WasFinished() && sizes.Size() == 1 &&
          sizes[0] == Output->GetSize() ? S_OK : E_FAIL;
    }
  };

  CObjectVector<CItem> Items;
  CObjectVector<CEncoder> Encoders;
  unsigned Count;
  unsigned Next;
  static void Run(void *context, size_t lane)
  {
    CZylSmallFiles &batch = *(CZylSmallFiles *)context;
    for (unsigned i = (unsigned)lane; i < batch.Count; i += kLanes)
    {
      CItem &item = batch.Items[i];
      try { item.Result = item.Encode(batch.Encoders[(unsigned)lane]); }
      catch (const std::bad_alloc &) { item.Result = E_OUTOFMEMORY; }
      catch (...) { item.Result = E_FAIL; }
      if (item.Result != S_OK) break;
    }
  }

public:
  enum { kLimit = 65536 };
  CZylSmallFiles(): Count(0), Next(0) {}

  bool Pending() const { return Next < Count; }

  // Граница словаря покрывает файл целиком. При изменении размера во время
  // чтения прекращаем упаковку до записи неполного потока.
  HRESULT Prepare(const CCompressionMethodMode &method, const CUpdateOptions &options,
      IArchiveUpdateCallback *callback, const CObjectVector<CUpdateItem> &updates,
      const UInt32 *indexes, unsigned remaining)
  {
    Next = Count = 0;
    while (Count < kBatch && Count < remaining)
    {
      const UInt64 size = updates[indexes[Count]].Size;
      if (!size || size > kLimit) break;
      if (Count == Items.Size()) Items.AddNew();
      CItem &item = Items[Count];
      CFolderInStream *stream = item.Stream.ClsPtr();
      stream->Need_CTime = options.Need_CTime;
      stream->Need_ATime = options.Need_ATime;
      stream->Need_MTime = options.Need_MTime;
      stream->Need_Attrib = options.Need_Attrib;
      stream->Init(callback, indexes + Count, 1);
      item.Data.Alloc(kLimit);
      item.Size = (size_t)size;
      RINOK(ReadStream_FALSE(stream, item.Data, item.Size))
      Byte extra;
      UInt32 read = 0;
      RINOK(item.Stream.Interface()->Read(&extra, 1, &read))
      if (read || !stream->WasFinished()) return E_FAIL;
      item.Result = E_FAIL;
      Count++;
    }
    if (!Count) return S_OK;
    while (Encoders.Size() < kLanes) { VECTOR_ADD_NEW_OBJECT(Encoders, CEncoder(method)) }
    dispatch_apply_f(kLanes, DISPATCH_APPLY_AUTO, this, Run);
    for (unsigned i = 0; i < Count; i++)
      RINOK(Items[i].Result)
    return S_OK;
  }

  // Данные записываются строго по порядку входов, независимо от порядка
  // завершения рабочих потоков. Первый файл задал общие параметры декодера.
  HRESULT Write(CFolderInStream *&stream, ISequentialOutStream *out, CArchiveDatabaseOut &db)
  {
    CItem &item = Items[Next++];
    stream = item.Stream.ClsPtr();
    const size_t n = item.Output->GetSize();
    RINOK(WriteStream(out, item.Output->GetBuffer(), n))
    db.PackSizes.Add(n);
    db.CoderUnpackSizes.Add(item.Size);
    return S_OK;
  }
};

}}
