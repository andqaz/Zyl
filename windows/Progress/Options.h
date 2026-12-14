// Общие параметры и переводы Zyl. Читаются из тех же файлов, которые сохраняет окно настроек.
#pragma once
#include <windows.h>
#include <filesystem>
#include <string>
#include <map>
namespace fs = std::filesystem;
enum class ConflictAction { Ask, Replace, Skip, KeepBoth };

struct Options
{
    // Индексы темы, формата и уровня в настройках. Ноль в полях числа потоков означает автоматический выбор.
    int theme{}, format{}, level{}, packThreads{}, extractThreads{};
    // Начальное решение для совпадающих имён. Выбор «Применить ко всем» действует только внутри операции.
    ConflictAction conflict = ConflictAction::Ask;
    // smart учитывает корневую папку. Остальные флаги отвечают за отдельные команды Проводника.
    bool smart = true, browseMenu = true, createMenu = true, extractMenu = true;
    // home указывает на установленные модули, profile — на настройки текущего пользователя.
    fs::path home, profile;
    // Код языка выбирает файл переводов из каталога Languages.
    std::string language;
    // Готовые строки Win32 в UTF-16, доступные по ключу ресурса.
    std::map<std::wstring, std::wstring> strings;

    std::wstring text(const wchar_t *key) const;
};

Options LoadOptions();

/// Загружает словарь из каталога программы. Пустой код выбирает язык Windows.
/// Неизвестная локаль использует английский. Ошибка чтения JSON передаётся вызывающему коду.
void LoadOptionsLanguage(Options &options, std::string lang);

std::wstring Wide(const std::string &text);

std::string Utf8(const std::wstring &text);
