// Системные пути берутся из Known Folders и корней синхронизации текущего пользователя.
// Поддерживает перенесённые библиотеки и облачные диски с произвольными буквами.
#include "Places.h"
#include "Locale.h"
#include <algorithm>
#include <memory>
#include <windows.h>

#include <sddl.h>
#include <shlobj.h>

namespace
{
std::wstring CurrentSid()
{
    HANDLE token{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return {};
    DWORD bytes{};
    GetTokenInformation(token, TokenUser, nullptr, 0, &bytes);
    std::vector<BYTE> buffer(bytes);
    bool success = GetTokenInformation(token, TokenUser, buffer.data(), bytes, &bytes);
    CloseHandle(token);
    wchar_t *sid{};
    if (!success || !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(buffer.data())->User.Sid, &sid))
        return {};
    std::wstring result(sid);
    LocalFree(sid);
    return result;
}

void CloudRoots(Places &places)
{
    auto sid = CurrentSid();
    if (sid.empty())
        return;
    HKEY key{};
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, LR"(SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\SyncRootManager)", 0,
                      KEY_READ, &key) != ERROR_SUCCESS)
        return;
    std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)> owner(key, RegCloseKey);
    for (DWORD i = 0;; ++i)
    {
        wchar_t id[256];
        DWORD length = ARRAYSIZE(id);
        if (RegEnumKeyExW(key, i, id, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            break;
        auto subkey = std::wstring(id) + L"\\UserSyncRoots";
        wchar_t path[32768];
        DWORD size = sizeof(path);
        if (RegGetValueW(key, subkey.c_str(), sid.c_str(), RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, path,
                         &size) != ERROR_SUCCESS)
            continue;
        std::wstring name(id);
        name = name.substr(0, name.find(L'!'));
        if (name == L"iCloudDrive")
            name = L"iCloud Drive";
        if (name == L"iCloudPhotos")
            name = L"iCloud Photos";
        std::filesystem::path folder(path);
        if (!folder.is_absolute() || folder.native().starts_with(L"\\\\") ||
            GetDriveTypeW(folder.root_path().c_str()) == DRIVE_REMOTE)
            continue;
        if (std::any_of(places.clouds.begin(), places.clouds.end(),
                        [&](const auto &place) { return place.path == folder; }))
            continue;
        if (std::any_of(places.clouds.begin(), places.clouds.end(),
                        [&](const auto &place) { return place.name == name; }))
            name = folder.filename().wstring();
        places.clouds.push_back({name, folder});
    }
}
} // namespace

std::vector<Place> LibraryFolders()
{
    std::vector<Place> library;
    auto known = [&](REFKNOWNFOLDERID id, const wchar_t *key, const wchar_t *name) {
        PWSTR path{};
        if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &path)))
            library.push_back({Tr(name), path, key});
        CoTaskMemFree(path);
    };
    known(FOLDERID_Desktop, L"Desktop", L"Рабочий стол");
    known(FOLDERID_Downloads, L"Downloads", L"Загрузки");
    known(FOLDERID_Documents, L"Documents", L"Документы");
    known(FOLDERID_Pictures, L"Pictures", L"Изображения");
    known(FOLDERID_Music, L"Music", L"Музыка");
    known(FOLDERID_Videos, L"Videos", L"Видео");
    return library;
}

Places ReadPlaces()
{
    Places places;
    places.library = LibraryFolders();
    auto mask = GetLogicalDrives();
    for (unsigned i = 0; i < 26; ++i)
    {
        if (!(mask & (1u << i)))
            continue;
        std::wstring root = L"A:\\";
        root[0] = wchar_t(L'A' + i);
        auto type = GetDriveTypeW(root.c_str());
        if (type == DRIVE_REMOTE || type == DRIVE_UNKNOWN || type == DRIVE_NO_ROOT_DIR)
            continue;
        wchar_t label[MAX_PATH]{};
        if (type == DRIVE_FIXED)
            GetVolumeInformationW(root.c_str(), label, ARRAYSIZE(label), nullptr, nullptr, nullptr, nullptr, 0);
        std::wstring name = label[0] ? label : Tr(type == DRIVE_FIXED ? L"Локальный диск" : L"Диск");
        if (name == L"Google Drive" || name == L"Яндекс.Диск" || name == L"pCloud Drive")
            places.clouds.push_back({name, root});
        places.drives.push_back({name + L" (" + root.substr(0, 2) + L")", root});
    }
    CloudRoots(places);
    return places;
}
