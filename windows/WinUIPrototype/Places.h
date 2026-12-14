// Источники локальной навигации для библиотеки, дисков и облачных папок WinUI.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

/// Отображаемое имя и реальный путь для перехода из панели или адресной строки.
struct Place
{
    std::wstring name;
    std::filesystem::path path;
    std::wstring libraryKey{};
};

/// Доступные группы. Сетевые диски и папки других пользователей исключены.
struct Places
{
    std::vector<Place> library, drives, clouds;
};

/// Возвращает перенаправленные системные папки с постоянными ключами для настроек.
std::vector<Place> LibraryFolders();

/// Получает конфигурацию текущего пользователя. Недоступные источники пропускаются.
Places ReadPlaces();
