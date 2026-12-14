// Настройки обновления WinUI. Установкой управляет штатный агент Zyl.
// Переносимый прототип только проверяет релизы и не заменяет свои файлы.
#include "../Desktop/ReleaseUpdate.h"
#include "../Updater/UpdateRequest.h"
#include "Locale.h"
#include "Shell.h"
#include <appmodel.h>
#include <fstream>
#include "WorkerApartment.h"

namespace
{
bool Store()
{
#ifdef ZYL_STORE_BUILD
    return true;
#else
    UINT32 length = 0;
    return GetCurrentPackageFullName(&length, nullptr) == ERROR_INSUFFICIENT_BUFFER;
#endif
}

bool Installed(const Options &o)
{
    return o.home.parent_path().filename() == L"versions" && zylupdate::Managed(o.home);
}

fs::path State(const Options &o)
{
    return Installed(o) ? zylupdate::InstallRoot(o.home) / L"update-state" : o.profile / L"winui-updates";
}

std::string ReadState(const fs::path &file)
{
    std::string value;
    std::ifstream(file) >> value;
    return value;
}

std::wstring LastCheck(const fs::path &file)
{
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &data))
        return {};
    FILETIME local{};
    SYSTEMTIME time{};
    wchar_t date[80]{}, clock[80]{};
    if (!FileTimeToLocalFileTime(&data.ftLastWriteTime, &local) || !FileTimeToSystemTime(&local, &time) ||
        !GetDateFormatEx(nullptr, DATE_SHORTDATE, &time, nullptr, date, 80, nullptr) ||
        !GetTimeFormatEx(nullptr, TIME_NOSECONDS, &time, nullptr, clock, 80))
        return {};
    return std::wstring(Tr(L"Последняя проверка")) + L" · " + date + L" " + clock;
}

// Поток не удерживает окно. Маркер с эксклюзивным доступом защищает от параллельных запросов.
void CheckPortable(fs::path state, bool manual)
{
    std::error_code ec;
    fs::create_directories(state, ec);
    if (ec)
        return;
    auto marker = state / L"last-check";
    Handle lock;
    lock.value = CreateFileW(marker.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock.value == INVALID_HANDLE_VALUE)
        return;
    auto last = fs::last_write_time(marker, ec);
    if (!manual && !ec && ReadState(state / L"status") != "checking" && fs::exists(state / L"status", ec) &&
        last <= fs::file_time_type::clock::now() && fs::file_time_type::clock::now() - last < std::chrono::hours(24))
        return;
    std::ofstream(state / L"status") << "checking";
    std::string status = "failed";
    try
    {
        WorkerApartment apartment;
        auto release = FindRelease(ZylVersion);
        status = release.version.empty() ? "current" : "available";
        std::ofstream(state / L"latest-version") << Utf8(release.version);
    }
    catch (const winrt::hresult_error &error)
    {
        OutputDebugStringW(error.message().c_str());
    }
    catch (const std::exception &error)
    {
        OutputDebugStringA(error.what());
    }
    std::ofstream(state / L"status") << status;
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    SetFileTime(lock.value, nullptr, nullptr, &now);
}

bool Check(const Options &o, bool manual)
{
    if (Installed(o))
        return zylupdate::Request(o.home, manual);
    try
    {
        std::thread(CheckPortable, State(o), manual).detach();
        return true;
    }
    catch (const std::system_error &error)
    {
        OutputDebugStringA(error.what());
        return false;
    }
}

bool Enabled(const Options &o)
{
    return Installed(o) ? !fs::exists(State(o) / L"disabled")
                        : GetPrivateProfileIntW(L"Zyl", L"CheckReleases", 0, (o.profile / L"winui.ini").c_str()) != 0;
}

void RefreshStatus(const Options &o, const controls::NavigationView &panel)
{
    auto state = State(o);
    auto phase = ReadState(state / L"status");
    // Если окно закрыли во время проверки, в кэше мог остаться незавершённый запрос.
    if (phase == "checking" && !Installed(o))
    {
        Handle probe(CreateFileW((state / L"last-check").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL, nullptr));
        if (probe.value != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION)
            phase = "failed";
    }
    auto version = ReadState(state / L"latest-version");
    auto label = o.text(L"UpdateState_idle");
    if (phase == "checking" || phase == "downloading" || phase == "ready" || phase == "activated" ||
        phase == "failed" || phase == "current")
        label = o.text((L"UpdateState_" + Wide(phase)).c_str());
    else if (phase == "available")
        label = o.text(L"AboutStatusAvailable");
    if ((phase == "available" || phase == "ready" || phase == "downloading") && !version.empty())
        label += L" · " + Wide(version);
    auto last = LastCheck(state / L"last-check");
    panel.FindName(L"UpdateStatus").as<controls::TextBlock>().Text(label);
    panel.FindName(L"LastCheck").as<controls::TextBlock>().Text(last);
    panel.FindName(L"CheckNow")
        .as<controls::Button>()
        .IsEnabled(phase != "checking" && phase != "downloading" && phase != "ready");
}
} // namespace

std::wstring Shell::VersionCaption() const
{
    auto caption = options.text(L"AboutVersion") + L" " + ZylVersion;
    if (Store())
        caption += L" (Microsoft Store)";
    return caption;
}

void Shell::InitUpdates()
{
    if (!Store() && Enabled(options))
        Check(options, false);
}

void Shell::BindUpdates(const controls::NavigationView &panel)
{
    if (Store())
    {
        panel.FindName(L"UpdatesTab").as<controls::NavigationViewItem>().Visibility(ui::Visibility::Collapsed);
        return;
    }
    auto installed = Installed(options);
    panel.FindName(L"Version").as<controls::TextBlock>().Text(std::wstring(L"Zyl ") + ZylVersion);
    auto title = installed ? options.text(L"AutoUpdate") : std::wstring(Tr(L"Проверять обновления автоматически"));
    panel.FindName(L"UpdateTitle").as<controls::TextBlock>().Text(title);
    panel.FindName(L"UpdateHint")
        .as<controls::TextBlock>()
        .Text(installed ? options.text(L"UpdateScheduleHint")
                        : std::wstring(
                              Tr(L"Проверка стабильных выпусков раз в сутки. Переносная сборка обновляется вручную.")));
    auto toggle = panel.FindName(L"AutoUpdate").as<controls::ToggleSwitch>();
    ui::Automation::AutomationProperties::SetName(toggle, title);
    toggle.IsOn(Enabled(options));
    toggle.Toggled([this, installed](Object const &sender, auto &&) {
        auto control = sender.as<controls::ToggleSwitch>();
        bool enabled = control.IsOn();
        if (enabled == Enabled(options))
            return;
        std::error_code error;
        auto disabled = State(options) / L"disabled";
        bool ok = true;
        if (!installed)
            ok = WritePrivateProfileStringW(L"Zyl", L"CheckReleases", enabled ? L"1" : L"0",
                                            (options.profile / L"winui.ini").c_str());
        else if (enabled)
            fs::remove(disabled, error);
        else
            ok = bool(std::ofstream(disabled) << "1");
        if (!ok || error)
        {
            control.IsOn(!enabled);
            Dialog(Tr(L"Ошибка"), Tr(L"Не удалось сохранить настройки"));
        }
        else if (enabled)
            Check(options, false);
    });
    auto button = panel.FindName(L"CheckNow").as<controls::Button>();
    button.Content(winrt::box_value(hstring(options.text(L"CheckUpdates"))));
    button.Click([this](auto &&, auto &&) {
        if (!Check(options, true))
            Dialog(Tr(L"Обновления"), options.text(L"UpdateFailed"));
        else
            preferences.FindName(L"UpdateStatus").as<controls::TextBlock>().Text(options.text(L"UpdateChecking"));
    });
    updateTimer = ui::DispatcherTimer();
    updateTimer.Interval(std::chrono::seconds(1));
    updateTimer.Tick([this](auto &&, auto &&) {
        if (inSettings &&
            preferences.FindName(L"UpdatesPage").as<controls::StackPanel>().Visibility() == ui::Visibility::Visible)
            RefreshStatus(options, preferences);
    });
    RefreshStatus(options, panel);
}
