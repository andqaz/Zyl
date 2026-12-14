// Единое действие для ассоциаций Windows и двойного щелчка в каталоге Zyl.
// Явные команды просмотра и распаковки не зависят от этой настройки.
#pragma once
#include "../Desktop/ArchiveDrop.h"
#include <filesystem>

namespace activation
{
inline constexpr wchar_t setting[] = L"ArchiveAction";

/// Считывает выбор из профиля для каждого запуска, включая изменения в другом окне.
/// Только явный выбор просмотра отключает стандартную распаковку рядом с архивом.
inline bool Browse(const std::filesystem::path &profile)
{
    return GetPrivateProfileIntW(L"Zyl", setting, 0, (profile / L"winui.ini").c_str()) == 1;
}

/// Проверяет путь по общему каталогу форматов и исключает каталоги с расширением архива.
inline bool Extract(const std::filesystem::path &profile, const std::wstring &path)
{
    return IsDroppedArchive(path) && !Browse(profile);
}
} // namespace activation
