// Регистрирует команды и типы ZIP и 7z для текущего пользователя Windows.
#include "Desktop.h"
#include "ExplorerPackage.h"
#include <shlobj.h>
#include <system_error>

static void Put(std::wstring key, const wchar_t *name, const std::wstring &s)
{
    // Функции реестра возвращают код ошибки непосредственно.
    auto rc = RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, s.c_str(),
                              static_cast<DWORD>((s.size() + 1) * sizeof(wchar_t)));
    if (rc)
        throw std::system_error(rc, std::system_category());
}

void Register(const Options &o)
{
    // Пути регистрации привязаны к классам текущего пользователя и исполняемым файлам Zyl.
    std::wstring c = L"Software\\Classes\\", exe = (o.home / L"Zyl.Desktop.exe").wstring(),
                 p = L"\"" + (o.home / L"Zyl.Progress.exe").wstring() + L"\"";
    for (auto ext : {L"zip", L"7z"})
    {
        // Отдельный ProgID описывает тип архива в Windows.
        auto prog = std::wstring(L"Zyl.Archive.") + ext;
        Put(c + prog, nullptr, L"Zyl · " + std::wstring(ext));
        Put(c + prog + L"\\DefaultIcon", nullptr,
            (o.home / L"Assets" / (ext == std::wstring(L"zip") ? L"Zip.ico" : L"SevenZip.ico")).wstring());
        Put(c + prog + L"\\shell\\open\\command", nullptr, p + L" extract \"%1\"");
        Put(c + L"." + ext + L"\\OpenWithProgids", prog.c_str(), L"");
        Put(L"Software\\Zyl\\Capabilities\\FileAssociations", (std::wstring(L".") + ext).c_str(), prog);
    }
    Put(L"Software\\Zyl\\Capabilities", L"ApplicationName", L"Zyl");
    Put(L"Software\\Zyl\\Capabilities", L"ApplicationDescription", L"Zyl · ZIP / 7z");
    Put(L"Software\\RegisteredApplications", L"Zyl", L"Software\\Zyl\\Capabilities");
    ApplyExplorerMenu(o);
}

static void DropVerb(const std::wstring &key)
{
    // Функции реестра возвращают код ошибки непосредственно.
    auto rc = RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
    if (rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND)
        throw std::system_error(rc, std::system_category());
}

void ApplyExplorerMenu(const Options &o)
{
    SyncExplorerPackage(o);
    // Пути регистрации привязаны к классам текущего пользователя и исполняемым файлам Zyl.
    std::wstring c = L"Software\\Classes\\", exe = (o.home / L"Zyl.Desktop.exe").wstring(),
                 p = L"\"" + (o.home / L"Zyl.Progress.exe").wstring() + L"\"";
    for (auto ext : {L"zip", L"7z"})
    {
        // Ветка команды формируется для соответствующего типа объекта.
        auto k = c + L"SystemFileAssociations\\." + ext + L"\\shell\\Zyl.Browse";
        // Команда извлечения регистрируется отдельно от просмотра.
        auto extract = c + L"SystemFileAssociations\\." + ext + L"\\shell\\Zyl.Extract";
        if (o.extractMenu)
        {
            Put(extract, nullptr, o.text(L"ExtractVerb"));
            Put(extract, L"Icon", exe);
            Put(extract + L"\\command", nullptr, p + L" extract \"%1\"");
        }
        else
            DropVerb(extract);
        if (!o.browseMenu)
        {
            DropVerb(k);
            continue;
        }
        Put(k, nullptr, o.text(L"BrowseVerb"));
        Put(k, L"Icon", exe);
        Put(k + L"\\command", nullptr, L"\"" + exe + L"\" browse \"%1\"");
    }
    for (auto kind : {L"*", L"Directory"})
    {
        // Ветка команды формируется для соответствующего типа объекта.
        auto k = c + kind + L"\\shell\\Zyl.Create";
        if (!o.createMenu)
        {
            DropVerb(k);
            continue;
        }
        Put(k, nullptr, o.text(L"CreateVerb"));
        Put(k, L"Icon", exe);
        Put(k + L"\\command", nullptr, p + L" create \"%1\"");
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
