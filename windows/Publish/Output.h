// Запись нового результата после UAC. Чтение выполняется с токеном
// обычного процесса Zyl. Защищённые каталоги удерживаются от подмены,
// готовые файлы не заменяются, новые объекты удаляются при ошибке.
#pragma once
#include "../WinUIPrototype/ProtectedOutput.h"
#include <memory>
#include <winrt/base.h>

namespace protected_output
{
/// Публикует только новые локальные объекты из плана WinUI.
/// При отказе или отмене выбрасывает исключение и откатывает созданные пути.
class Output
{
    HANDLE reader, cancel;
    std::vector<std::unique_ptr<Handle>> created;
    std::set<fs::path> locked;
    std::vector<std::unique_ptr<Handle>> locks;
    std::vector<char> buffer = std::vector<char>(1024 * 1024);

    void Check()
    {
        if (WaitForSingleObject(cancel, 0) != WAIT_TIMEOUT)
            throw winrt::hresult_canceled();
    }

    static void Validate(const fs::path &path)
    {
        if (!path.is_absolute() || path.root_name().native().size() != 2 ||
            path != path.lexically_normal() || path.filename().empty() ||
            path.relative_path().native().find_first_of(L":*?\"<>|/") != std::wstring::npos)
            throw winrt::hresult_invalid_argument();
    }

    void Lock(const fs::path &folder, bool own = false)
    {
        if (!locked.insert(folder).second) return;
        auto dir = std::make_unique<Handle>(CreateFileW(folder.c_str(), FILE_READ_ATTRIBUTES | (own ? DELETE : 0),
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        winrt::check_bool(dir->value != INVALID_HANDLE_VALUE);
        BY_HANDLE_FILE_INFORMATION info{};
        winrt::check_bool(GetFileInformationByHandle(dir->value, &info));
        if ((info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != FILE_ATTRIBUTE_DIRECTORY)
            throw winrt::hresult_access_denied();
        (own ? created : locks).push_back(std::move(dir));
    }

    // Не открываем источник от имени администратора даже при смене пути.
    void Copy(const fs::path &source, const fs::path &target)
    {
        Check();
        Validate(target);
        Handle input;
        BY_HANDLE_FILE_INFORMATION info{};
        std::vector<fs::path> children;
        if (reader) winrt::check_bool(ImpersonateLoggedOnUser(reader));
        try
        {
            input.value = CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            winrt::check_bool(input.value != INVALID_HANDLE_VALUE);
            winrt::check_bool(GetFileInformationByHandle(input.value, &info));
            if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) throw winrt::hresult_access_denied();
            if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                for (const auto &item : fs::directory_iterator(source))
                    children.push_back(item.path().filename());
        }
        catch (...)
        {
            if (reader) RevertToSelf();
            throw;
        }
        if (reader) winrt::check_bool(RevertToSelf());
        if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            winrt::check_bool(CreateDirectoryW(target.c_str(), nullptr));
            Lock(target, true);
            for (const auto &name : children) Copy(source / name, target / name);
            return;
        }
        auto file = std::make_unique<Handle>(CreateFileW(target.c_str(), GENERIC_WRITE | DELETE, 0, nullptr,
                                                        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        winrt::check_bool(file->value != INVALID_HANDLE_VALUE);
        auto output = file->value;
        created.push_back(std::move(file));
        for (;;)
        {
            Check();
            DWORD count = 0, written = 0;
            winrt::check_bool(ReadFile(input.value, buffer.data(), DWORD(buffer.size()), &count, nullptr));
            if (!count) break;
            winrt::check_bool(WriteFile(output, buffer.data(), count, &written, nullptr));
            if (count != written) throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_WRITE_FAULT));
        }
        winrt::check_bool(SetFileTime(output, nullptr, nullptr, &info.ftLastWriteTime));
    }

  public:
    /// Дескрипторы остаются у вызывающего кода. В обычном процессе Store токен не нужен.
    Output(HANDLE token, HANDLE stop) : reader(token), cancel(stop) {}

    /// Проверяет план и фиксирует весь набор только при полном успехе.
    /// При сохранении без UAC восстанавливает вложенные каталоги внутри выбранной папки.
    void Run(const Moves &files, const fs::path &selected = {})
    {
        for (const auto &[from, to] : files)
        {
            Validate(from);
            Validate(to);
            fs::path current = to.root_path();
            bool inside = !reader && current == selected;
            for (const auto &part : to.parent_path().relative_path())
            {
                current /= part;
                bool make = inside && GetFileAttributesW(current.c_str()) == INVALID_FILE_ATTRIBUTES &&
                            GetLastError() == ERROR_FILE_NOT_FOUND;
                if (make) winrt::check_bool(CreateDirectoryW(current.c_str(), nullptr));
                Lock(current, make);
                if (!reader && current == selected) inside = true;
            }
            Copy(from, to);
        }
        created.clear();
    }

    ~Output()
    {
        // Откат по уже открытым дескрипторам исключает удаление чужого
        // файла после подмены пути. Закрываем детей до родительской папки.
        FILE_DISPOSITION_INFO remove{TRUE};
        while (!created.empty())
        {
            if (!SetFileInformationByHandle(created.back()->value, FileDispositionInfo, &remove, sizeof(remove)))
                OutputDebugStringW(L"Zyl: incomplete output cleanup\n");
            created.pop_back();
        }
    }
};
} // namespace protected_output
