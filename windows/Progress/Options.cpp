// Загружает параметры, проверяет диапазоны и декодирует словарь с помощью системного Windows.Data.Json.
#include "../../shared/formats.h"
#include "Options.h"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <shlobj.h>
#include <fstream>
#include <algorithm>
using namespace winrt::Windows::Data::Json;

std::wstring Wide(const std::string &text)
{
    return std::wstring(winrt::to_hstring(text));
}

std::string Utf8(const std::wstring &text)
{
    return winrt::to_string(text);
}

static std::string Read(const fs::path &file)
{
    std::ifstream stream(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), {}};
}

std::wstring Options::text(const wchar_t *key) const
{
    // При отсутствующем переводе сам ключ позволяет распознать проблемную строку.
    auto it = strings.find(key);
    return it == strings.end() ? key : it->second;
}

Options LoadOptions()
{
    // Сначала действуют значения по умолчанию, затем сохранённый профиль.
    Options result;
    // Путь текущего модуля определяет расположение кодеков и переводов.
    wchar_t exe[32768];
    // Возвращённая длина позволяет отличить корректное имя модуля от усечённого пути.
    DWORD len = GetModuleFileNameW(nullptr, exe, 32768);
    if (!len || len == 32768)
        throw std::runtime_error("Application path");
    result.home = fs::path(exe).parent_path();
    // Строку пути к LocalAppData выделяет оболочка.
    PWSTR local = nullptr;
    winrt::check_hresult(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local));
    // Настройки текущего пользователя отделены от каталога программы.
    fs::path profile = fs::path(local) / L"Zyl";
    CoTaskMemFree(local);
    result.profile = profile;
    // Отсутствующий или некорректный JSON оставляет штатные значения.
    JsonObject settings{nullptr};
    if (JsonObject::TryParse(Wide(Read(profile / L"preferences.json")), settings))
    {
        // Значения старого профиля ограничиваем текущим диапазоном элемента.
        auto number = [&](const wchar_t *key, int max) {
            // Числа JSON читаются как double перед преобразованием в индекс.
            double n = settings.GetNamedNumber(key, 0);
            return static_cast<int>(std::clamp(n, 0.0, double(max)));
        };
        result.theme = number(L"Theme", 2);
        result.format = number(L"Format", int(ZYL_FORMAT_COUNT)-1);
        result.level = number(L"Level", 2);
        result.packThreads = number(L"PackThreads", 8);
        result.conflict = static_cast<ConflictAction>(number(L"FileConflict", 3));
        result.extractThreads = number(L"ExtractThreads", 8);
        result.browseMenu = settings.GetNamedBoolean(L"BrowseMenu", true);
        result.extractMenu = settings.GetNamedBoolean(L"ExtractMenu", result.browseMenu);
        result.createMenu = settings.GetNamedBoolean(L"CreateMenu", true);
        result.smart = settings.GetNamedBoolean(L"SmartRoot", true);
    }
    // Сохранённый язык имеет приоритет над локалью Windows.
    LoadOptionsLanguage(result, Read(profile / L"language"));
    return result;
}

void LoadOptionsLanguage(Options &result, std::string lang)
{
    if (lang.empty())
    {
        // Язык интерфейса пользователя задаёт исходную локализацию при первом запуске.
        auto id = PRIMARYLANGID(GetUserDefaultUILanguage());
        lang = id == LANG_RUSSIAN ? "ru" : id == LANG_KAZAK ? "kk" : "en";
    }
    if (lang.size() != 2 || lang.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos ||
        !fs::exists(result.home / L"Languages" / (lang + ".json")))
        lang = "en";
    // Файл выбранного языка загружается один раз для этого профиля.
    auto words = JsonObject::Parse(Wide(Read(result.home / L"Languages" / (lang + ".json"))));
    decltype(result.strings) strings;
    for (auto const &pair : words)
        strings.emplace(std::wstring(pair.Key()), std::wstring(pair.Value().GetString()));
    result.strings = std::move(strings);
    result.language = std::move(lang);
}
