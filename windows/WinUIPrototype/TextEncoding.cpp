// Определение кодировки содержимого для обоих режимов просмотра WinUI.
// Системная ICU анализирует только ограниченный образец, декодируется весь файл.
#include "TextEncoding.h"
#include <icu.h>
#include <memory>
#include <stdexcept>
#include <windows.h>
#pragma comment(lib, "icu.lib")

namespace
{
unsigned LegacyPage(std::string_view bytes)
{
    UErrorCode status = U_ZERO_ERROR;
    std::unique_ptr<UCharsetDetector, decltype(&ucsdet_close)> detector(ucsdet_open(&status), ucsdet_close);
    if (!detector || U_FAILURE(status))
        return 0;
    ucsdet_setText(detector.get(), bytes.data(), static_cast<int>(bytes.size()), &status);
    const auto match = ucsdet_detect(detector.get(), &status);
    if (!match || U_FAILURE(status))
        return 0;
    const auto name = ucsdet_getName(match, &status);
    if (!name || ucsdet_getConfidence(match, &status) < 15 || U_FAILURE(status))
        return 0;
    static constexpr struct
    {
        const char *name;
        unsigned page;
    } pages[] = {{"windows-1251", 1251}, {"KOI8-R", 20866},      {"ISO-8859-5", 28595}, {"ISO-8859-2", 28592},
                 {"ISO-8859-1", 1252},   {"windows-1252", 1252}, {"Shift_JIS", 932},    {"GB18030", 54936},
                 {"Big5", 950},          {"EUC-KR", 949},        {"EUC-JP", 51932},     {"ISO-8859-7", 1253},
                 {"ISO-8859-9", 1254},   {"windows-1256", 1256}, {"ISO-8859-8-I", 1255}};
    for (auto [label, page] : pages)
        if (!_stricmp(name, label) && IsValidCodePage(page))
            return page;
    return 0;
}

unsigned GuessLegacy(std::string_view bytes)
{
    // В INI и журналах GUID и латинские ключи подавляют сигнал коротких подписей.
    std::string words;
    size_t dosLetters = 0;
    for (unsigned char c : bytes)
    {
        if (c >= 128)
        {
            words += char(c);
            if (c <= 0xaf || (c >= 0xe0 && c <= 0xf1))
                ++dosLetters;
        }
        else if (!words.empty() && words.back() != ' ')
            words += ' ';
        if (words.size() >= 32768)
            break;
    }
    const auto page = LegacyPage(bytes.substr(0, 32768));
    if (page == 932 || page == 949 || page == 950 || page == 54936 || page == 51932)
        return page;
    // Для DOS 866 у ICU нет отдельной модели. Проверяем гипотезу через Windows-1251.
    if (dosLetters >= 3 && dosLetters * 2 > words.size())
    {
        auto wide = DecodeText(words, 866);
        std::string ansi(wide.size(), ' ');
        if (WideCharToMultiByte(1251, 0, wide.data(), int(wide.size()), ansi.data(), int(ansi.size()), " ", nullptr) &&
            LegacyPage(ansi) == 1251)
            return 866;
    }
    const auto compact = LegacyPage(words);
    if (compact == 1251 || compact == 20866 || compact == 28595)
        return compact;
    if (page)
        return page;
    return GetACP() == CP_UTF8 ? 1252 : GetACP();
}
} // namespace

unsigned DetectTextPage(std::string_view bytes)
{
    if (bytes.starts_with("\xff\xfe"))
        return 1200;
    if (bytes.starts_with("\xfe\xff"))
        return 1201;
    if (bytes.find('\0') != bytes.npos)
    {
        int flags = IS_TEXT_UNICODE_STATISTICS | IS_TEXT_UNICODE_REVERSE_STATISTICS;
        IsTextUnicode(bytes.data(), int(bytes.size()), &flags);
        if (flags == IS_TEXT_UNICODE_STATISTICS)
            return 1200;
        if (flags == IS_TEXT_UNICODE_REVERSE_STATISTICS)
            return 1201;
        throw std::runtime_error("Binary data");
    }
    if (bytes.empty() || bytes.starts_with("\xef\xbb\xbf") ||
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), int(bytes.size()), nullptr, 0))
        return CP_UTF8;
    return GuessLegacy(bytes);
}

std::wstring DecodeText(std::string_view bytes, unsigned page)
{
    std::wstring text;
    if (page == 1200 || page == 1201)
    {
        if (bytes.size() % 2)
            throw std::runtime_error("Incomplete UTF-16");
        text.reserve(bytes.size() / 2);
        for (size_t i = 0; i < bytes.size(); i += 2)
        {
            unsigned char a = bytes[i], b = bytes[i + 1];
            text.push_back(wchar_t(page == 1200 ? a + (b << 8) : b + (a << 8)));
        }
        if (!text.empty() && !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), int(text.size()), nullptr,
                                                  0, nullptr, nullptr))
            throw std::runtime_error("Invalid UTF-16");
    }
    else if (!bytes.empty())
    {
        text.resize(bytes.size());
        int n = MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, bytes.data(), int(bytes.size()), text.data(),
                                    int(text.size()));
        if (!n)
            throw std::runtime_error("Invalid text");
        text.resize(n);
    }
    if (text.starts_with(L'\ufeff'))
        text.erase(0, 1);
    if (text.find(L'\0') != text.npos)
        throw std::runtime_error("Binary data");
    return text;
}
