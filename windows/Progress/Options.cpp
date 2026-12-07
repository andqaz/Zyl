// Загружает параметры, проверяет диапазоны и декодирует словарь с помощью системного Windows.Data.Json.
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
    auto it = strings.find(key);
    return it == strings.end() ? key : it->second;
}

Options LoadOptions()
{
    Options result;
    wchar_t exe[32768];
    DWORD len = GetModuleFileNameW(nullptr, exe, 32768);
    if (!len || len == 32768)
        throw std::runtime_error("Application path");
    result.home = fs::path(exe).parent_path();
    PWSTR local = nullptr;
    winrt::check_hresult(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local));
    fs::path profile = fs::path(local) / L"Zyl";
    CoTaskMemFree(local);
    result.profile = profile;
    JsonObject settings{nullptr};
    if (JsonObject::TryParse(Wide(Read(profile / L"preferences.json")), settings))
    {
        auto number = [&](const wchar_t *key, int max) {
            double n = settings.GetNamedNumber(key, 0);
            return static_cast<int>(std::clamp(n, 0.0, double(max)));
        };
        result.theme = number(L"Theme", 2);
        result.format = number(L"Format", 1);
        result.level = number(L"Level", 2);
        result.packThreads = number(L"PackThreads", 8);
        result.conflict = static_cast<ConflictAction>(number(L"FileConflict", 3));
        result.extractThreads = number(L"ExtractThreads", 8);
        result.browseMenu = settings.GetNamedBoolean(L"BrowseMenu", true);
        result.extractMenu = settings.GetNamedBoolean(L"ExtractMenu", result.browseMenu);
        result.createMenu = settings.GetNamedBoolean(L"CreateMenu", true);
        result.smart = settings.GetNamedBoolean(L"SmartRoot", true);
    }
    auto lang = Read(profile / L"language");
    if (lang.empty())
    {
        auto id = PRIMARYLANGID(GetUserDefaultUILanguage());
        lang = id == LANG_RUSSIAN ? "ru" : id == LANG_KAZAK ? "kk" : "en";
    }
    if (lang != "ru" && lang != "kk")
        lang = "en";
    result.language = lang;
    auto words = JsonObject::Parse(Wide(Read(result.home / L"Languages" / (lang + ".json"))));
    for (auto const &pair : words)
        result.strings.emplace(std::wstring(pair.Key()), std::wstring(pair.Value().GetString()));
    return result;
}
