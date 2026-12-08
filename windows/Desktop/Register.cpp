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

static void DropVerb(const std::wstring &key);

static void RemoveValue(const std::wstring &key, const std::wstring &name)
{
    auto rc = RegDeleteKeyValueW(HKEY_CURRENT_USER, key.c_str(), name.c_str());
    if (rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND)
        throw std::system_error(rc, std::system_category());
}

void RegisterTypes(const Options &o, bool zip, bool seven)
{
    // Пути регистрации привязаны к классам текущего пользователя и исполняемым файлам Zyl.
    std::wstring c = L"Software\\Classes\\", exe = (o.home / L"Zyl.Desktop.exe").wstring(),
                 p = L"\"" + (o.home / L"Zyl.Progress.exe").wstring() + L"\"";
    for (auto ext : {L"zip", L"7z"})
    {
        // Отдельный ProgID описывает тип архива в Windows.
        auto prog = std::wstring(L"Zyl.Archive.") + ext;
        if (!(std::wstring_view(ext) == L"zip" ? zip : seven)) {
            DropVerb(c + prog);
            RemoveValue(c + L"." + ext + L"\\OpenWithProgids", prog);
            RemoveValue(L"Software\\Zyl\\Capabilities\\FileAssociations", std::wstring(L".") + ext);
            continue;
        }
        Put(c + prog, nullptr, L"Zyl · " + std::wstring(ext));
        // Отрицательный индекс указывает на стабильный ID группы ресурсов со всеми размерами.
        const int icon = std::wstring_view(ext) == L"zip" ? ID_ICON_ZIP : ID_ICON_7Z;
        Put(c + prog + L"\\DefaultIcon", nullptr, L"\"" + exe + L"\",-" + std::to_wstring(icon));
        Put(c + prog + L"\\shell\\open\\command", nullptr, p + L" extract \"%1\"");
        Put(c + L"." + ext + L"\\OpenWithProgids", prog.c_str(), L"");
        Put(L"Software\\Zyl\\Capabilities\\FileAssociations", (std::wstring(L".") + ext).c_str(), prog);
    }
    if (!zip && !seven) {
        DropVerb(L"Software\\Zyl");
        RemoveValue(L"Software\\RegisteredApplications", L"Zyl");
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        return;
    }
    Put(L"Software\\Zyl\\Capabilities", L"ApplicationName", L"Zyl");
    Put(L"Software\\Zyl\\Capabilities", L"ApplicationDescription", L"Zyl · ZIP / 7z");
    Put(L"Software\\RegisteredApplications", L"Zyl", L"Software\\Zyl\\Capabilities");
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

void Register(const Options &o)
{
    RegisterTypes(o, true, true);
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

void RefreshExplorerLabels(const Options &o)
{
    // Открываем только существующие ключи: отключённые пользователем команды не появятся при обновлении.
    const std::wstring base = L"Software\\Classes\\";
    auto update = [&](const std::wstring &path, const wchar_t *label) {
        HKEY key{};
        LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, (base + path).c_str(), 0, KEY_SET_VALUE, &key);
        if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) return;
        if (rc) throw std::system_error(rc, std::system_category());
        auto text = o.text(label);
        rc = RegSetValueExW(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE *>(text.c_str()),
                            DWORD((text.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
        if (rc) throw std::system_error(rc, std::system_category());
    };
    for (auto ext : {L".zip", L".7z"}) {
        auto prefix = std::wstring(L"SystemFileAssociations\\") + ext + L"\\shell\\Zyl.";
        update(prefix + L"Browse", L"BrowseVerb");
        update(prefix + L"Extract", L"ExtractVerb");
    }
    for (auto kind : {L"*", L"Directory"})
        update(std::wstring(kind) + L"\\shell\\Zyl.Create", L"CreateVerb");
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
