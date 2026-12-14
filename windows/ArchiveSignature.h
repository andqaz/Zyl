// Быстрый допуск к нативным обработчикам Windows. При несовпадении
// заголовка и расширения разбор выполняет общее ядро Zyl.
#pragma once
#include <windows.h>
#include <filesystem>
#include <string_view>

namespace zyl {
// Сверяет только сигнатуру перед выбором оптимизированного пути.
// Полную проверку контейнера выполняет соответствующий декодер.
inline bool MatchesHeader(const std::filesystem::path &path, const wchar_t *ext)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE |
                              FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    char bytes[8]{};
    DWORD count = 0;
    if (!_wcsicmp(ext,L".iso") || !_wcsicmp(ext,L".img") || !_wcsicmp(ext,L".dmg")) {
        const bool dmg = !_wcsicmp(ext,L".dmg");
        LARGE_INTEGER offset{};
        offset.QuadPart = dmg ? -512 : 16 * 2048 + 1;
        const bool read = SetFilePointerEx(file,offset,nullptr,dmg ? FILE_END : FILE_BEGIN) &&
                          ReadFile(file,bytes,sizeof bytes,&count,nullptr);
        CloseHandle(file);
        if (!read) return false;
        if (dmg) return count >= 4 && !memcmp(bytes,"koly",4);
        const std::string_view marker(bytes,count >= 5 ? 5 : 0);
        return marker == "CD001" || marker == "BEA01" || marker == "NSR02" || marker == "NSR03";
    }
    const bool ok = ReadFile(file, bytes, sizeof bytes, &count, nullptr);
    CloseHandle(file);
    if (!ok) return false;
    const std::string_view data(bytes, count);
    auto starts = [&](std::string_view magic) { return data.substr(0, magic.size()) == magic; };
    if (!_wcsicmp(ext, L".zip")) return starts("PK");
    if (!_wcsicmp(ext, L".7z")) return starts("7z\xbc\xaf\x27\x1c");
    if (!_wcsicmp(ext, L".cab")) return starts("MSCF");
    if (!_wcsicmp(ext, L".wim")) return starts("MSWIM");
    if (!_wcsicmp(ext, L".gz")) return starts("\x1f\x8b\x08");
    if (!_wcsicmp(ext, L".xz")) return starts("\xfd" "7zXZ");
    if (!_wcsicmp(ext, L".bz2")) return starts("BZh");
    if (!_wcsicmp(ext, L".zst")) return starts("\x28\xb5\x2f\xfd");
    if (!_wcsicmp(ext, L".lz4")) return starts("\x04\x22\x4d\x18");
    return false;
}
}
