// Обрабатывает команды установщика до запуска окна в обоих интерфейсах Windows.
// Регистрацию типов файлов и меню выполняют общие службы Desktop.
#include "Desktop.h"
#include <system_error>

int RunSetupCommand(Options &options, const std::vector<std::wstring> &args)
{
    const auto count = args.size();
    if (count == 3 && args[1] == L"--integration" && args[2] == L"stop")
    {
        try
        {
            StopInstalledProcesses(options.home);
            return 0;
        }
        catch (const std::system_error &error)
        {
            return error.code().value();
        }
    }
    if (count == 3 && args[1] == L"--integration" && args[2] == L"sync")
    {
        ApplyExplorerMenu(options);
        return 0;
    }
    if (count == 3 && args[1] == L"--integration" && args[2] == L"labels")
    {
        RefreshExplorerLabels(options);
        return 0;
    }
    if (count == 7 && args[1] == L"--integration" && args[2] == L"groups")
    {
        try
        {
            const bool archives = args[3] == L"1";
            RegisterTypes(options, archives, archives, archives, args[4] == L"1", args[5] == L"1");
            SetSetupMenu(options, args[6] == L"1", true);
            return 0;
        }
        catch (...)
        {
            return 1;
        }
    }
    if ((count == 5 || count == 6) && args[1] == L"--integration")
    {
        try
        {
            const bool others = count == 6 && args[5] == L"1";
            RegisterTypes(options, args[2] == L"1", args[3] == L"1", others, others, others);
            SetSetupMenu(options, args[4] == L"1", args[4] != L"remove");
            return 0;
        }
        catch (...)
        {
            return 1;
        }
    }
    if (count == 2 && args[1] == L"--register")
    {
        Register(options);
        return 0;
    }
    return ERROR_INVALID_PARAMETER;
}
