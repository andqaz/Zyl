// Согласует регистрацию COM-обработчика Windows 11 с выбранными командами Проводника.
#include "../Updater/UpdateRequest.h"
#include "ExplorerPackage.h"
#include <future>
#include <shlwapi.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Management.Deployment.h>
#include <winrt/Windows.Storage.h>

using namespace winrt::Windows::Management::Deployment;
using winrt::Windows::Foundation::Uri;

static Uri FileUri(const fs::path &path)
{
    // Буфер для file URI после экранирования пути Windows.
    wchar_t url[32768];
    // UrlCreateFromPathW получает ёмкость и возвращает фактическую длину.
    DWORD size = ARRAYSIZE(url);
    winrt::check_hresult(UrlCreateFromPathW(path.c_str(), url, &size, 0));
    return Uri(url);
}

static void Check(const DeploymentResult &result)
{
    if (FAILED(result.ExtendedErrorCode()))
        throw winrt::hresult_error(result.ExtendedErrorCode(), result.ErrorText());
}

void SyncExplorerPackage(const Options &options)
{
    // Сборка 22000 служит нижней границей современного меню Windows 11.
    OSVERSIONINFOEXW version{sizeof(version)};
    version.dwBuildNumber = 22000;
    if (!VerifyVersionInfoW(&version, VER_BUILDNUMBER, VerSetConditionMask(0, VER_BUILDNUMBER, VER_GREATER_EQUAL)))
        return;
    std::async(std::launch::async, [&] {
        winrt::init_apartment();
        // Регистрация выполняется в отдельном COM apartment.
        PackageManager manager;
        // Одной включённой команды достаточно для сохранения регистрации пакета.
        bool wanted = options.browseMenu || options.createMenu || options.extractMenu;
        // Манифест идентичности хранится рядом с внешними файлами приложения.
        auto manifest = zylupdate::InstallRoot(options.home) / L"Identity" / L"AppxManifest.xml";
        for (auto package : manager.FindPackagesForUser(L"", L"Zyl.Explorer_0t36pspsekb6c"))
        {
            if (!wanted)
                Check(manager.RemovePackageAsync(package.Id().FullName()).get());
            else if (package.Id().Version().Build == 5 &&
                     fs::equivalent(manifest.parent_path(), std::wstring(package.InstalledLocation().Path())))
                return;
        }
        if (wanted)
        {
            // Без разрешения на регистрацию неподписанного пакета остаются обычные команды Проводника.
            DWORD enabled = 0, size = sizeof(enabled);
            if (RegGetValueW(HKEY_LOCAL_MACHINE,
                    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AppModelUnlock",
                    L"AllowDevelopmentWithoutDevLicense", RRF_RT_REG_DWORD, nullptr, &enabled, &size)
                    != ERROR_SUCCESS || !enabled)
                return;
            // Указываем каталог исполняемых файлов отдельно от манифеста.
            RegisterPackageOptions registration;
            registration.DeveloperMode(true);
            registration.ExternalLocationUri(FileUri(zylupdate::InstallRoot(options.home)));
            Check(manager.RegisterPackageByUriAsync(FileUri(manifest), registration).get());
        }
    }).get();
}
