// Проверяет публикацию ZIP через тот же Win32-код, что и WinUI.
// Принимает путь нового каталога теста, не открывает пользовательские архивы.
#include "../WinUIPrototype/ZIPCommit.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace
{
void Check(bool ok)
{
    if (!ok)
        throw std::runtime_error("ZIP commit invariant");
}

std::string Read(const fs::path &file)
{
    std::ifstream in(file);
    std::string data;
    Check(bool(in >> data));
    return data;
}
}

// Создаёт собственный набор. При ошибке возвращает ненулевой код для тестового драйвера.
int wmain(int argc, wchar_t **argv)
try
{
    Check(argc == 2);
    fs::path dir(argv[1]);
    Check(fs::create_directory(dir));
    auto source = dir / L"source.zip", next = dir / L"next.zip", backup = dir / L"original.zip";
    std::ofstream(source) << "old";
    std::ofstream(next) << "new";
    HANDLE lock = CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    Check(lock != INVALID_HANDLE_VALUE);
    auto blocked = zipcommit::Commit(source, next, backup);
    CloseHandle(lock);
    Check(blocked.error && !blocked.preserve && Read(source) == "old" && Read(next) == "new");
    std::cout << "Win32 blocked: " << blocked.error << std::endl;
    // Воспроизводим состояние после первого переименования и до второго.
    fs::rename(source, backup);
    auto restored = zipcommit::Restore(source, backup, ERROR_UNABLE_TO_MOVE_REPLACEMENT_2);
    Check(restored.error && !restored.preserve && Read(source) == "old" && !fs::exists(backup));
    auto done = zipcommit::Commit(source, next, backup);
    Check(!done.error && Read(source) == "new" && Read(backup) == "old");
    auto conflict = zipcommit::Restore(source, backup, ERROR_ALREADY_EXISTS);
    Check(conflict.preserve && Read(source) == "new" && Read(backup) == "old");
    std::cout << "PASS restore, commit, conflict" << std::endl;
    return 0;
}
catch (const std::exception &error)
{
    std::cerr << error.what() << std::endl;
    return 1;
}
