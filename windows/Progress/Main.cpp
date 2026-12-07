// Точка входа Win32. Подготавливает тему, изоляцию процесса и возвращает выбранный путь окну просмотра.
#include "Operation.h"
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
        int count = 0;
        LPWSTR *args = CommandLineToArgvW(GetCommandLineW(), &count);
        if (!args)
            return 1;
        std::vector<std::wstring> argv(args, args + count);
        LocalFree(args);
        if (count < 3 || (argv[1] != L"create" && argv[1] != L"extract" && argv[1] != L"test"))
            return 1;
        Operation op;
        op.test = argv[1] == L"test";
        op.create = argv[1] == L"create";
        op.source = fs::absolute(argv[2]);
        if (count >= 4 && argv[3] != L"--password")
            op.output = fs::absolute(argv[3]);
        if (count >= 4 && argv.back() == L"--password")
        {
            std::string bytes;
            std::getline(std::cin, bytes);
            if (!bytes.empty() && bytes.back() == '\r')
                bytes.pop_back();
            op.password = Wide(bytes);
            SecureZeroMemory(bytes.data(), bytes.size());
        }
        op.options = LoadOptions();
        InitJob(op);
        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&controls);
        int result = ShowProgress(op);
        if (!op.published.empty())
        {
            auto data = Utf8(op.published.wstring()) + "\n";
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
