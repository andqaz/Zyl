// Проверяет выбор стабильной версии и проверку SHA-256 на настоящем установщике из GitHub.
// Этот тест только читает релиз и загружает файл в переданный временный каталог.
#include "../Desktop/ReleaseUpdate.h"
#include <iostream>
#include <winrt/base.h>

int wmain(int argc, wchar_t **argv)
{
    try {
        if (argc != 2) return 2;
        winrt::init_apartment();
        std::wstring json = LR"({"draft":false,"prerelease":false,"tag_name":"v1.10.0","assets":[{"name":"Zyl-1.10.0-Windows-Setup-x64.exe","size":5,"digest":"sha256:)";
        json += std::wstring(64, L'a') + LR"("}]})";
        if (ParseRelease(json, L"1.9.9").version != L"1.10.0" ||
            !ParseRelease(json, L"1.10.0").version.empty() || !ParseRelease(json, L"2.0.0").version.empty()) return 3;
        auto info = FindRelease(L"0.0.0");
        std::atomic_bool cancel{};
        std::atomic_int progress{};
        {
            auto package = DownloadRelease(info, argv[1], progress, cancel);
            if (progress != 100 || fs::file_size(package->file) != info.size) return 4;
            std::wcout << info.version << L" " << info.size << L" bytes, SHA-256 verified\n";
        }
        info.digest.front() = info.digest.front() == L'0' ? L'1' : L'0';
        try { DownloadRelease(info, argv[1], progress, cancel); return 5; }
        catch (const std::runtime_error &e) { if (std::string(e.what()) != "SHA-256 mismatch") throw; }
        cancel = true;
        try { DownloadRelease(info, argv[1], progress, cancel); return 6; }
        catch (const std::runtime_error &e) { if (std::string(e.what()) != "Cancelled") throw; }
        return fs::is_empty(fs::path(argv[1]) / L"Updates") ? 0 : 7;
    } catch (const winrt::hresult_error &e) { std::wcerr << e.message().c_str(); return 1; }
    catch (const std::exception &e) { std::cerr << e.what(); return 1; }
}
