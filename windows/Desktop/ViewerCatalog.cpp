// Читает внутренний формат ZYC1/ZYC2 из cmd/zyl/viewer_catalog.go. Не строит
// дерево JSON и проверяет границы записей до выделения памяти для имён.
#include "Desktop.h"
#include <fstream>
#include <limits>

namespace {
class CatalogInput {
    std::ifstream input;
    uintmax_t remaining;
    std::string bytes;

public:
    explicit CatalogInput(const fs::path &path) : input(path, std::ios::binary), remaining(fs::file_size(path))
    {
        input.exceptions(std::ios::failbit | std::ios::badbit);
    }

    // Windows x64 и ARM64 хранят целые в порядке little-endian.
    template<class T> T number()
    {
        if (remaining < sizeof(T)) throw std::runtime_error("Truncated catalog");
        T value;
        input.read(reinterpret_cast<char *>(&value), sizeof(value));
        remaining -= sizeof(value);
        return value;
    }

    std::wstring text(uint32_t length)
    {
        if (length > remaining || length > INT_MAX) throw std::runtime_error("Invalid catalog string");
        if (!length) return {};
        bytes.resize(length);
        input.read(bytes.data(), length);
        remaining -= length;
        const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), length, nullptr, 0);
        if (!size) throw std::runtime_error("Invalid catalog UTF-8");
        std::wstring result(size, L'\0');
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), length, result.data(), size))
            throw std::runtime_error("Invalid catalog UTF-8");
        return result;
    }

    uintmax_t left() const { return remaining; }
};
}

// Возвращает каталог только после проверки всех строк и конца файла.
std::vector<Entry> ReadViewerCatalog(const fs::path &path, unsigned codePage, std::wstring *autoEncoding, CatalogPreview *preview, std::stop_token stop)
{
    CatalogInput input(path);
    const auto version = input.text(4);
    const bool dated = version == L"ZYC2";
    if (!dated && version != L"ZYC1") throw std::runtime_error("Invalid catalog header");
    auto count = input.number<uint32_t>();
    auto label = input.text(input.number<uint32_t>());
    const size_t rowBytes = (dated ? sizeof(uint32_t) : 0) + sizeof(uint64_t) + 2 * sizeof(uint32_t) + sizeof(uint8_t);
    if (count > INT_MAX || count > input.left() / rowBytes) throw std::runtime_error("Invalid catalog length");
    std::vector<Entry> entries;
    entries.reserve(count);
    constexpr size_t previewLimit = 256;
    for (uint32_t i = 0; i < count; ++i) {
        if (stop.stop_requested()) return {};
        auto size = input.number<uint64_t>();
        auto page = input.number<uint32_t>();
        const auto day = dated ? input.number<uint32_t>() : 0;
        auto length = input.number<uint32_t>();
        auto flags = input.number<uint8_t>();
        if (flags > 3) throw std::runtime_error("Invalid catalog flags");
        const auto resolved = page ? page : codePage;
        if (resolved > UINT16_MAX) throw std::runtime_error("Invalid catalog code page");
        entries.push_back({input.text(length), size, bool(flags & 1), bool(flags & 2), static_cast<uint16_t>(resolved), day});
        if (preview && entries.size() == previewLimit && count >= backgroundThreshold)
            preview->set_value(entries);
    }
    if (input.left()) throw std::runtime_error("Trailing catalog data");
    if (autoEncoding) *autoEncoding = std::move(label);
    return entries;
}
