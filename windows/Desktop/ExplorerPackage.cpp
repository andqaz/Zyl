// Согласует регистрацию COM-обработчика Windows 11 с выбранными командами Проводника.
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
    wchar_t url[32768];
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
    OSVERSIONINFOEXW version{sizeof(version)};
    version.dwBuildNumber = 22000;
    if (!VerifyVersionInfoW(&version, VER_BUILDNUMBER, VerSetConditionMask(0, VER_BUILDNUMBER, VER_GREATER_EQUAL)))
        return;
    std::async(std::launch::async, [&] {
        winrt::init_apartment();
        PackageManager manager;
        bool wanted = options.browseMenu || options.createMenu || options.extractMenu;
        auto manifest = options.home / L"Identity" / L"AppxManifest.xml";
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
            RegisterPackageOptions registration;
            registration.DeveloperMode(true);
            registration.ExternalLocationUri(FileUri(options.home));
            Check(manager.RegisterPackageByUriAsync(FileUri(manifest), registration).get());
        }
    }).get();
}
