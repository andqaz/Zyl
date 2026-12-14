// Проверяет декодирование текста WinUI без запуска интерфейса.
// Необязательный аргумент — путь к исходному ShellDetails.ini в Windows-1251.
#include "../WinUIPrototype/TextEncoding.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <windows.h>

/// Сравнивает автоматический выбор и результат ручного декодирования с эталоном.
int wmain(int argc, wchar_t **argv)
{
    for (unsigned page : {1251u, 866u, 20866u, 65001u})
    {
        std::wstring original = L"Привет мир";
        std::string bytes(64, 0);
        bytes.resize(
            WideCharToMultiByte(page, 0, original.data(), int(original.size()), bytes.data(), 64, nullptr, nullptr));
        auto actual = DetectTextPage(bytes);
        std::cout << page << " -> " << actual << std::endl;
        assert(actual == page && DecodeText(bytes, page) == original);
    }
    using namespace std::string_literals;
    for (auto bytes : {"\xff\xfe\x2f\x04"s, "\xfe\xff\x04\x2f"s, "\xef\xbb\xbf\xd0\xaf"s})
        assert(DecodeText(bytes, DetectTextPage(bytes)) == L"Я");
    assert(DecodeText("", 65001).empty());
    try
    {
        DecodeText("A\0B"s, 65001);
        assert(false);
    }
    catch (const std::runtime_error &)
    {
    }
    if (argc == 2)
    {
        std::ifstream input(argv[1], std::ios::binary);
        std::string bytes{std::istreambuf_iterator<char>(input), {}};
        auto page = DetectTextPage(bytes);
        std::cout << "ShellDetails.ini -> " << page << std::endl;
        assert(page == 1251 && DecodeText(bytes, page).find(L"Caption=Размер") != std::wstring::npos);
    }
}
