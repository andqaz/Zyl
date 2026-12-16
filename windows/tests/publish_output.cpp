// Проверка записи MSIX без повышения прав. Работает в отдельном каталоге
// внутри build, проверяет копирование дерева, отмену и откат при конфликте.
#include "../Publish/Output.h"
#include <fstream>
#include <iostream>

namespace
{
void Require(bool condition)
{
    if (!condition) throw std::runtime_error("Unexpected publication result");
}

std::string Read(const fs::path &file)
{
    std::ifstream input(file);
    return {std::istreambuf_iterator<char>(input), {}};
}
} // namespace

int wmain()
{
    auto build = fs::canonical(L"build");
    auto root = build / (L"publish-check-" + std::to_wstring(GetCurrentProcessId()));
    if (!fs::create_directory(root)) return 2;
    int status = 0;
    try
    {
        Handle token, stop(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        winrt::check_bool(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE, &token.value));
        auto src = root / L"source";
        fs::create_directories(src / L"nested");
        fs::create_directory(src / L"empty");
        std::ofstream(src / L"nested" / L"report.txt") << "report";
        auto file = src / L"nested" / L"report.txt";
        auto publish = [&](const protected_output::Moves &moves) {
            protected_output::Output(token.value, stop.value).Run(moves);
        };
        publish({{src, root / L"out"}});
        Require(Read(root / L"out/nested/report.txt") == "report" && fs::is_empty(root / L"out/empty"));
        auto chosen = root / L"chosen";
        fs::create_directory(chosen);
        auto nested = chosen / L"album" / L"2026" / L"фото.txt";
        protected_output::Output(nullptr, stop.value).Run({{file, nested}, {src, chosen / L"copy"}}, chosen);
        Require(Read(nested) == "report" && fs::is_empty(chosen / L"copy/empty"));
        std::cout << "PASS Store destination with missing subdirectories\n";
        auto keep = root / L"original.txt";
        std::ofstream(keep) << "original";
        try
        {
            publish({{src, root / L"rollback"}, {file, keep}});
            Require(false);
        }
        catch (const winrt::hresult_error &error)
        {
            Require(error.code() == HRESULT_FROM_WIN32(ERROR_FILE_EXISTS));
        }
        Require(!fs::exists(root / L"rollback") && Read(keep) == "original");
        SetEvent(stop.value);
        try
        {
            publish({{file, root / L"cancelled"}});
            Require(false);
        }
        catch (const winrt::hresult_canceled &) {}
        Require(!fs::exists(root / L"cancelled") && Read(file) == "report");
        std::cout << "PASS nested files, empty directory, no overwrite, rollback, cancel\n";
    }
    catch (...)
    {
        std::cerr << "Failure " << std::hex << winrt::to_hresult().value << '\n';
        status = 1;
    }
    if (fs::canonical(root) != root || root.parent_path() != build) return 2;
    for (auto &entry : fs::recursive_directory_iterator(root))
        if (GetFileAttributesW(entry.path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) return 2;
    fs::remove_all(root);
    return status;
}
