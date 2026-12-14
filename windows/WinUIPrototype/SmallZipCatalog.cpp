// Читает только центральный каталог небольших однодисковых ZIP без расширений.
// При неоднозначных метаданных весь каталог заново читает основной декодер Zyl.
// Данные файлов здесь не извлекаются и пути на диске не создаются.
#include "SmallZipCatalog.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <span>

namespace
{
using Bytes = std::span<const BYTE>;
constexpr size_t footerSize = 22, headerSize = 46;
constexpr DWORD maxDirectory = 1 << 20;
constexpr unsigned utf8Flag = 1 << 11;

// Все поддерживаемые архитектуры Windows используют little-endian.
// Границы фиксированной части записи проверяются до разбора её полей.
template <typename T> T Field(Bytes bytes, size_t offset)
{
    T value;
    memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

bool ReadAt(HANDLE file, int64_t offset, std::span<BYTE> data)
{
    LARGE_INTEGER pos{};
    pos.QuadPart = offset;
    DWORD read{};
    return SetFilePointerEx(file, pos, nullptr, FILE_BEGIN) &&
           ReadFile(file, data.data(), DWORD(data.size()), &read, nullptr) && read == data.size();
}

bool ParseEntry(Bytes &bytes, DWORD directory, Entry &entry, bool &utf8)
{
    if (bytes.size() < headerSize || Field<DWORD>(bytes, 0) != 0x02014b50)
        return false;
    const auto flags = Field<WORD>(bytes, 8), method = Field<WORD>(bytes, 10);
    const auto length = Field<WORD>(bytes, 28), date = Field<WORD>(bytes, 14);
    const auto offset = Field<DWORD>(bytes, 42), packed = Field<DWORD>(bytes, 20);
    if (!length || headerSize + length > bytes.size() || (flags & ~(utf8Flag | 0x0e)) ||
        (method != 0 && method != 8) || Field<DWORD>(bytes, 30) || Field<WORD>(bytes, 34) ||
        offset >= directory || directory - offset < 30 || packed > directory - offset - 30 ||
        Field<DWORD>(bytes, 24) == MAXDWORD || Field<WORD>(bytes, 12) % 32 > 29 ||
        (Field<WORD>(bytes, 12) >> 11) > 23 || ((Field<WORD>(bytes, 12) >> 5) & 63) > 59)
        return false;
    const unsigned year = 1980 + (date >> 9), month = (date >> 5) & 15, day = date & 31;
    if (!std::chrono::year_month_day(std::chrono::year(year), std::chrono::month(month), std::chrono::day(day)).ok())
        return false;
    auto name = bytes.subspan(headerSize, length);
    if (std::any_of(name.begin(), name.end(), [flags](BYTE c) { return !c || (c >= 128 && !(flags & utf8Flag)); }))
        return false;
    entry.name.resize(length);
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reinterpret_cast<const char *>(name.data()),
                                length, entry.name.data(), length);
    if (!n)
        return false;
    entry.name.resize(n);
    const auto creator = bytes[5];
    const auto attrs = Field<DWORD>(bytes, 38);
    if (creator != 0 && creator != 3)
        return false;
    entry.folder = entry.name.back() == L'/' || (creator == 3 ? (attrs >> 28) == 4 : (attrs & 16) != 0);
    entry.size = Field<DWORD>(bytes, 24);
    entry.modifiedDay = year * 10000 + month * 100 + day;
    utf8 |= (flags & utf8Flag) != 0;
    bytes = bytes.subspan(headerSize + length);
    return true;
}
} // namespace

std::optional<std::vector<Entry>> SmallZipCatalog(const fs::path &path, std::wstring *label, std::stop_token stop)
{
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    LARGE_INTEGER size{};
    std::array<BYTE, footerSize> tail{};
    std::array<BYTE, 4> magic{};
    if (file.value == INVALID_HANDLE_VALUE || !GetFileSizeEx(file.value, &size) ||
        size.QuadPart < 30 + headerSize + footerSize || size.QuadPart >= MAXDWORD ||
        !ReadAt(file.value, 0, magic) || Field<DWORD>(magic, 0) != 0x04034b50 ||
        !ReadAt(file.value, size.QuadPart - footerSize, tail) || Field<DWORD>(tail, 0) != 0x06054b50 ||
        Field<DWORD>(tail, 4) || Field<WORD>(tail, 20))
        return std::nullopt;
    const auto count = Field<WORD>(tail, 10);
    const auto start = Field<DWORD>(tail, 16), length = Field<DWORD>(tail, 12);
    if (!count || count >= backgroundThreshold || count != Field<WORD>(tail, 8) ||
        length > maxDirectory || length < count * headerSize || uint64_t(start) + length + footerSize != size.QuadPart)
        return std::nullopt;
    std::vector<BYTE> directory(length);
    if (!ReadAt(file.value, start, directory))
        return std::nullopt;
    Bytes bytes(directory);
    bool utf8 = false;
    std::vector<Entry> entries(count);
    for (auto &entry : entries)
    {
        if (stop.stop_requested())
            return std::vector<Entry>{};
        if (!ParseEntry(bytes, start, entry, utf8))
            return std::nullopt;
    }
    if (!bytes.empty())
        return std::nullopt;
    if (label)
        *label = utf8 ? L"UTF-8" : L"ASCII";
    return entries;
}
