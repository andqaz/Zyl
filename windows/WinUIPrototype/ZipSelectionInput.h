// Входной поток SDK 7-Zip для небольшого ZIP с несколькими выбранными записями в WinUI.
// Читает удерживаемый снимок один раз без отображения файла в память.
// Для больших архивов сохраняется обычный поток с произвольным доступом.
#pragma once
#include "../SingleStream/CodecStreams.h"
#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <system_error>

namespace selection
{
/// Предоставляет SDK независимую позицию чтения в неизменяемой копии файла.
class ZipInput final : public IInStream, public CMyUnknownImp
{
    Z7_COM_UNKNOWN_IMP_2(IInStream, ISequentialInStream)
    std::unique_ptr<BYTE[]> bytes;
    UInt64 length;
    UInt64 position{};

    ZipInput(HANDLE file, DWORD size) : bytes(std::make_unique_for_overwrite<BYTE[]>(size)), length(size)
    {
        DWORD read{};
        if (!SetFilePointerEx(file, {}, nullptr, FILE_BEGIN) || !ReadFile(file, bytes.get(), size, &read, nullptr))
            throw std::system_error(GetLastError(), std::system_category());
        if (read != size)
            throw std::system_error(ERROR_HANDLE_EOF, std::system_category());
    }

  public:
    /// Возвращает поток для заблокированного файла. Дескриптор остаётся у вызывающего.
    /// Ошибки определения длины и чтения передаются как system_error.
    static CMyComPtr<IInStream> Open(HANDLE file, size_t selected)
    {
        constexpr DWORD maxBytes = 256 << 10;
        constexpr size_t minFiles = 12;
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file, &size))
            throw std::system_error(GetLastError(), std::system_category());
        if (selected >= minFiles && size.QuadPart > 0 && size.QuadPart <= maxBytes)
            return new ZipInput(file, DWORD(size.QuadPart));
        return new FileInput(file);
    }

    /// Читает не более count байт. За концом потока возвращает нулевую длину.
    STDMETHOD(Read)(void *dest, UInt32 count, UInt32 *done) noexcept override
    {
        const auto n = position >= length ? 0u : UInt32(std::min<UInt64>(count, length - position));
        if (n)
            memcpy(dest, bytes.get() + position, n);
        position += n;
        if (done)
            *done = n;
        return S_OK;
    }

    /// Меняет позицию относительно начала, текущего смещения или конца.
    /// Отклоняет отрицательный результат и переполнение без изменения позиции.
    STDMETHOD(Seek)(Int64 offset, UInt32 origin, UInt64 *result) noexcept override
    {
        if (origin > STREAM_SEEK_END)
            return STG_E_INVALIDFUNCTION;
        const auto base = Int64(origin == STREAM_SEEK_SET ? 0 : origin == STREAM_SEEK_CUR ? position : length);
        if (offset < -base || offset > std::numeric_limits<Int64>::max() - base)
            return STG_E_INVALIDFUNCTION;
        position = UInt64(base + offset);
        if (result)
            *result = position;
        return S_OK;
    }
};
} // namespace selection
