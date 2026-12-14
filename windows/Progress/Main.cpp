// Точка входа Win32. Подготавливает тему, изоляцию процесса и возвращает выбранный путь окну просмотра.
#include "Operation.h"
#include "ShellSelection.h"
#include "../../shared/formats.h"
#include <winrt/base.h>
#include <commctrl.h>
#include <shellapi.h>
#include <iostream>

int ShowProgress(Operation &operation);

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    try
    {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        // Количество аргументов возвращает парсер оболочки Windows.
        int count = 0;
        // Массив аргументов выделен оболочкой единым блоком и освобождается через LocalFree.
        LPWSTR *args = CommandLineToArgvW(GetCommandLineW(), &count);
        if (!args)
            return 1;
        // Собственные строки переживают освобождение массива оболочки.
        std::vector<std::wstring> argv(args, args + count);
        LocalFree(args);
        const bool selection = count == 4 && argv[1] == L"create-selection";
        if (!selection && (count < 3 || (argv[1] != L"create" && argv[1] != L"extract" && argv[1] != L"test" && argv[1] != L"repair")))
            return 1;
        // Задание полностью подготовлено перед созданием окна прогресса.
        Operation op;
        op.repair = argv[1] == L"repair";
        op.test = argv[1] == L"test";
        op.create = selection || argv[1] == L"create";
        op.options = LoadOptions();
        if (selection) {
            op.selected = ReadShellSelection(argv[2], argv[3]);
            op.source = op.selected.front();
            const auto parent = op.source.parent_path();
            auto name = parent.filename().wstring();
            if (name.empty() || parent == parent.root_path()) name = op.options.text(L"ArchiveBaseName");
            op.output = parent / (name + L"." + zylDefaultFormat(op.options.format)->ext);
        } else {
            op.source = fs::absolute(argv[2]);
            if (count >= 4 && argv[3] != L"--password")
                op.output = fs::absolute(argv[3]);
            if (count >= 4 && argv.back() == L"--password")
            {
                // Входной поток может содержать пароль от просмотрщика.
                std::string bytes;
                std::getline(std::cin, bytes);
                if (!bytes.empty() && bytes.back() == '\r')
                    bytes.pop_back();
                op.password = Wide(bytes);
                SecureZeroMemory(bytes.data(), bytes.size());
            }
        }
        InitJob(op);
        // Регистрация класса progress bar должна предшествовать созданию диалога.
        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&controls);
        // Код диалога становится кодом завершения операции.
        int result = ShowProgress(op);
        if (!op.published.empty())
        {
            // Фактический путь передаётся вызывающей стороне в UTF-8.
            auto data = Utf8(op.published.wstring()) + "\n";
            // Стандартный вывод сообщает число отправленных байтов.
            DWORD written;
            WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
        }
        SecureZeroMemory(op.password.data(), op.password.size() * sizeof(wchar_t));
        return result;
    }
    catch (const std::exception &e)
    {
        MessageBoxW(nullptr, Wide(e.what()).c_str(), L"Zyl", MB_ICONERROR);
        return 1;
    }
}
