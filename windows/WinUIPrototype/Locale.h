// Языки интерфейса WinUI. Порядок первых пунктов совместим с сохранённым профилем.
#pragma once
#include "../Progress/Options.h"
#include <iterator>
#include <string_view>

/// Код файла локализации и название на родном языке.
struct UiLanguage
{
    const char *code;
    const wchar_t *name;
};

inline constexpr UiLanguage uiLanguages[] = {
    {"en", L"English"},  {"ru", L"Русский"}, {"kk", L"Қазақша"},  {"es", L"Español"},  {"pt", L"Português (Brasil)"},
    {"fr", L"Français"}, {"de", L"Deutsch"}, {"it", L"Italiano"}, {"zh", L"简体中文"}, {"ja", L"日本語"},
    {"ko", L"한국어"}};

/// Возвращает индекс настройки языка, ноль соответствует языку системы.
int LanguageIndex(const Options &options);
/// Загружает подписи WinUI и словарь операций до построения окна.
void SetUiLanguage(Options &options);
/// Возвращает строку из словаря или исходную подпись для неизвестного ключа.
const wchar_t *Tr(const wchar_t *label);
/// Экранирует перевод при подстановке в текстовые атрибуты XAML.
std::wstring LocalMarkup(std::wstring markup);

/// Размер файла с единицами выбранного языка оболочки.
std::wstring LocalSize(uint64_t bytes);
