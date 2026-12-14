// Проверяет выбор действия при запуске файла из Windows на изолированном профиле.
// Файлы проверяют маршрутизацию расширений без обращения к реестру и кодекам.
#include "../../shared/formats.h"
#include "../WinUIPrototype/ArchiveActivation.h"
#include <cassert>
#include <fstream>
#include <iostream>

int main()
{
    const auto root = fs::current_path() / (L"activation-" + std::to_wstring(GetCurrentProcessId()));
    assert(fs::create_directory(root));
    const auto ini = root / L"winui.ini";
    for (auto value : {L"", L"1", L"0", L"99"})
    {
        if (*value)
            assert(WritePrivateProfileStringW(L"Zyl", activation::setting, value, ini.c_str()));
        auto verify = [&](const fs::path &path, bool archive) {
            std::ofstream(path).close();
            assert(activation::Extract(root, path.wstring()) == (archive && *value != L'1'));
            fs::remove(path);
        };
        for (auto &type : zylFormats)
            verify(root / (std::wstring(L"пример 1.") + type.ext), true);
        verify(root / L"Test.ZIP", true);
        verify(root / L"Part.7z.001", true);
        verify(root / L"notes.txt", false);
        auto folder = root / L"Folder.zip";
        fs::create_directory(folder);
        assert(!activation::Extract(root, folder.wstring()));
        fs::remove(folder);
    }
    fs::remove(ini);
    fs::remove(root);
    std::cout << ZYL_FORMAT_COUNT << " formats, aliases, parts, ordinary files, folders, four settings OK\n";
}
