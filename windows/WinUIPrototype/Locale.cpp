// Единый выбор языка для WinUI, диалогов ядра и локальной справки.
// Словарь заполняется до запуска рабочих потоков и остаётся неизменным.
#include "Locale.h"
#include "../Desktop/Process.h"
#include <shlwapi.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

namespace
{
std::map<std::wstring, std::wstring, std::less<>> labels;

std::string SystemLanguage()
{
    wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
    if (LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0))
    {
        std::wstring_view name(locale);
        for (const auto &language : uiLanguages)
            if (name.substr(0, name.find(L'-')) == Wide(language.code))
                return language.code;
    }
    return "en";
}

std::wstring EscapeAttribute(std::wstring_view text)
{
    std::wstring result;
    for (auto c : text)
        switch (c)
        {
        case L'&':
            result += L"&amp;";
            break;
        case L'<':
            result += L"&lt;";
            break;
        case L'"':
            result += L"&quot;";
            break;
        default:
            result += c;
        }
    return result;
}
} // namespace

int LanguageIndex(const Options &options)
{
    int inherited = 0;
    if (fs::exists(options.profile / L"language"))
        for (size_t i = 0; i < std::size(uiLanguages); ++i)
            if (options.language == uiLanguages[i].code)
                inherited = static_cast<int>(i + 1);
    auto index = GetPrivateProfileIntW(L"Zyl", L"Language", inherited, (options.profile / L"winui.ini").c_str());
    return index <= std::size(uiLanguages) ? static_cast<int>(index) : inherited;
}

void SetUiLanguage(Options &options)
{
    const int index = LanguageIndex(options);
    auto code = index ? std::string(uiLanguages[index - 1].code) : SystemLanguage();
    auto file = [&](const std::string &lang) { return options.home / L"Strings" / (lang + ".json"); };
    if (!fs::exists(file(code)) || !fs::exists(options.home / L"Languages" / (code + ".json")))
        code = "en";
    LoadOptionsLanguage(options, code);
    using namespace winrt::Windows::Data::Json;
    auto words = JsonObject::Parse(Wide(ReadBytes(file(code))));
    for (const auto &word : words)
        labels.emplace(std::wstring(word.Key()), std::wstring(word.Value().GetString()));
}

const wchar_t *Tr(const wchar_t *label)
{
    auto it = labels.find(label);
    return it == labels.end() ? label : it->second.c_str();
}

std::wstring LocalMarkup(std::wstring markup)
{
    size_t pos = 0;
    while ((pos = markup.find(L'"', pos)) != markup.npos)
    {
        auto end = markup.find(L'"', ++pos);
        if (end == markup.npos)
            break;
        auto it = labels.find(std::wstring_view(markup).substr(pos, end - pos));
        if (it == labels.end())
        {
            pos = end + 1;
            continue;
        }
        auto value = EscapeAttribute(it->second);
        markup.replace(pos, end - pos, value);
        pos += value.size() + 1;
    }
    return markup;
}

std::wstring LocalSize(uint64_t bytes)
{
    if (bytes < 1024)
        return std::to_wstring(bytes) + Tr(L" байт");
    wchar_t text[64]{};
    StrFormatByteSizeW(bytes, text, 64);
    return text;
}
