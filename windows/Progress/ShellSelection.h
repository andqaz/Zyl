// Читает снимок выделения из секции памяти Проводника до открытия окна прогресса.
#pragma once
#include <winrt/base.h>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

/// Возвращает абсолютные пути. Повреждённое задание отклоняется целиком.
inline std::vector<std::wstring> ReadShellSelection(const std::wstring &id, const std::wstring &length) {
    winrt::handle mapping(reinterpret_cast<HANDLE>(std::stoull(id)));
    const auto bytes = std::stoull(length);
    if (!bytes || bytes > MAXDWORD || bytes % sizeof(wchar_t)) throw std::runtime_error("Invalid selection size");
    auto data = static_cast<const wchar_t *>(MapViewOfFile(mapping.get(), FILE_MAP_READ, 0, 0, bytes));
    winrt::check_bool(data != nullptr);
    std::unique_ptr<const void, decltype(&UnmapViewOfFile)> view(data, UnmapViewOfFile);
    std::wstring_view remaining(data, bytes / sizeof(wchar_t));
    std::vector<std::wstring> paths;
    while (!remaining.empty()) {
        const auto end = remaining.find(L'\0');
        if (!end || end == remaining.npos) throw std::runtime_error("Invalid selection path");
        paths.emplace_back(remaining.substr(0, end));
        if (!std::filesystem::path(paths.back()).is_absolute()) throw std::runtime_error("Expected absolute path");
        remaining.remove_prefix(end + 1);
    }
    return paths;
}
