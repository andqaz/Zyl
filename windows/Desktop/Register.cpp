// Регистрирует команды и типы ZIP и 7z для текущего пользователя Windows.
#include "../Updater/UpdateRequest.h"
#include "../../shared/formats.h"
#include "Desktop.h"
#include "ExplorerPackage.h"
#include <fstream>
#include <winrt/base.h>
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

void RegisterTypes(const Options &o, bool zip, bool seven, bool rar, bool images, bool others)
{
    // Пути регистрации привязаны к классам текущего пользователя и исполняемым файлам Zyl.
    std::wstring c = L"Software\\Classes\\", exe = (zylupdate::InstallRoot(o.home) / L"Zyl.Desktop.exe").wstring(),
                 p = L"\"" + (zylupdate::InstallRoot(o.home) / L"Zyl.Progress.exe").wstring() + L"\"";
    for (const auto &type : zylFormats)
    {
        const auto ext = type.ext;
        // Отдельный ProgID описывает тип архива в Windows.
        auto prog = std::wstring(L"Zyl.Archive.") + ext;
        const std::wstring_view extension(ext);
        bool enabled = others;
        if (extension == L"zip") enabled = zip;
        else if (extension == L"7z") enabled = seven;
        else if (extension == L"rar") enabled = rar;
        else if (extension == L"iso" || extension == L"dmg" ||
                 extension == L"img" || extension == L"wim") enabled = images;
        if (!enabled) {
            DropVerb(c + prog);
            RemoveValue(c + L"." + ext + L"\\OpenWithProgids", prog);
            RemoveValue(L"Software\\Zyl\\Capabilities\\FileAssociations", std::wstring(L".") + ext);
            continue;
        }
        Put(c + prog, nullptr, L"Zyl · " + std::wstring(ext));
        // Отрицательный индекс указывает на стабильный ID группы ресурсов со всеми размерами.
        const int icon = type.icon;
        Put(c + prog + L"\\DefaultIcon", nullptr, L"\"" + exe + L"\",-" + std::to_wstring(icon));
#ifdef ZYL_WINUI
        Put(c + prog + L"\\shell\\open\\command", nullptr, L"\"" + exe + L"\" \"%1\"");
#else
        Put(c + prog + L"\\shell\\open\\command", nullptr, p + L" extract \"%1\"");
#endif
        Put(c + L"." + ext + L"\\OpenWithProgids", prog.c_str(), L"");
        Put(L"Software\\Zyl\\Capabilities\\FileAssociations", (std::wstring(L".") + ext).c_str(), prog);
    }
    if (!zip && !seven && !rar && !images && !others) {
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
    RegisterTypes(o, true, true, true, true, true);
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
    // Пути регистрации привязаны к классам текущего пользователя и исполняемым файлам Zyl.
    std::wstring c = L"Software\\Classes\\", exe = (zylupdate::InstallRoot(o.home) / L"Zyl.Desktop.exe").wstring(),
                 p = L"\"" + (zylupdate::InstallRoot(o.home) / L"Zyl.Progress.exe").wstring() + L"\"";
    const auto menuIcon = (zylupdate::InstallRoot(o.home) / L"Assets" / L"Zyl.ico").wstring();
    for (const auto &type : zylFormats)
    {
        const auto ext = type.ext;
        // Ветка команды формируется для соответствующего типа объекта.
        auto k = c + L"SystemFileAssociations\\." + ext + L"\\shell\\Zyl.Browse";
        // Команда извлечения регистрируется отдельно от просмотра.
        auto extract = c + L"SystemFileAssociations\\." + ext + L"\\shell\\Zyl.Extract";
        if (o.extractMenu)
        {
            Put(extract, nullptr, o.text(L"ExtractVerb"));
            Put(extract, L"Icon", menuIcon);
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
        Put(k, L"Icon", menuIcon);
        Put(k + L"\\command", nullptr, L"\"" + exe + L"\" browse \"%1\"");
    }
    auto sfx = c + L"SystemFileAssociations\\.zip\\shell\\Zyl.Sfx";
    if (o.createMenu) {
        Put(sfx, nullptr, o.text(L"SfxVerb"));
        Put(sfx, L"Icon", menuIcon);
        Put(sfx, L"MultiSelectModel", L"Single");
        Put(sfx + L"\\command", nullptr, L"\"" + exe + L"\" sfx \"%1\"");
    } else DropVerb(sfx);
    // Общий класс даёт Проводнику одну команду даже при смешанном выделении.
    for (auto kind : {L"*", L"Directory"}) DropVerb(c + kind + L"\\shell\\Zyl.Create");
    const std::wstring clsid = L"{512ae58e-ef59-4bd1-8476-1b45bd5d930f}";
    auto server = c + L"CLSID\\" + clsid;
    auto verb = c + L"AllFilesystemObjects\\shell\\Zyl.Create";
    if (o.createMenu) {
        Put(server + L"\\InprocServer32", nullptr, (zylupdate::InstallRoot(o.home) / L"Zyl.Shell.dll").wstring());
        Put(server + L"\\InprocServer32", L"ThreadingModel", L"Apartment");
        Put(verb, nullptr, o.text(L"CreateVerb"));
        Put(verb, L"Icon", menuIcon);
        Put(verb, L"MultiSelectModel", L"Player");
        Put(verb, L"ExplorerCommandHandler", clsid);
    } else {
        DropVerb(verb);
        DropVerb(server);
    }
    // Классические команды должны быть доступны даже при отказе службы AppX.
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    try {
        SyncExplorerPackage(o);
    } catch (const winrt::hresult_error &error) {
        if (!o.createMenu && !o.browseMenu && !o.extractMenu) throw;
        // Сбой дополнительного пакета не должен откатывать готовые классические команды.
        fs::create_directories(o.profile);
        std::ofstream log(o.profile / L"explorer-integration.log", std::ios::app);
        log << "AppX: 0x" << std::hex << static_cast<unsigned>(error.code().value)
            << " " << winrt::to_string(error.message()) << '\n';
    }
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
    for (const auto &type : zylFormats) {
        auto ext = L"." + std::wstring(type.ext);
        auto prefix = std::wstring(L"SystemFileAssociations\\") + ext + L"\\shell\\Zyl.";
        update(prefix + L"Browse", L"BrowseVerb");
        update(prefix + L"Extract", L"ExtractVerb");
    }
    update(L"SystemFileAssociations\\.zip\\shell\\Zyl.Sfx", L"SfxVerb");
    update(L"AllFilesystemObjects\\shell\\Zyl.Create", L"CreateVerb");
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
