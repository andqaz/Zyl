// Запускает Windows App Runtime и подключает стандартные типы WinUI к XAML.
#include "Locale.h"
#include "WinUI.h"
STDAPI WindowsAppRuntime_EnsureIsLoaded();
#include "../Desktop/Process.h"
#include <appmodel.h>
#include <commctrl.h>
#include <optional>
#include <shellapi.h>

#include "ArchiveActivation.h"
#include "QuickTask.h"
#include "Shell.h"
#include "TransferActivation.h"
#include "TransferStack.h"
namespace
{
struct Startup
{
    Options options;
    std::optional<int> setupResult;
    bool stack{};
    fs::path initial;
    CatalogRead early;
    std::unique_ptr<QuickTask> command;
    std::wstring focus;
    explicit Startup(std::wstring id) : focus(std::move(id))
    {
        options = LoadOptions();
        auto file = options.profile / L"winui.ini";
        auto read = [&](const wchar_t *key, int value, int max) {
            int v = int(GetPrivateProfileIntW(L"Zyl", key, value, file.c_str()));
            return v >= 0 && v <= max ? v : value;
        };
        SetUiLanguage(options);
        options.theme = read(L"Theme", options.theme, 2);
        options.format = read(L"Format", options.format, 10);
        options.level = read(L"Level", options.level, 2);
        options.packThreads = read(L"Pack", options.packThreads, 8);
        options.extractThreads = read(L"Unpack", options.extractThreads, 8);
        options.conflict = ConflictAction(read(L"Conflict", int(options.conflict), 3));
        options.smart = read(L"Smart", options.smart, 1) != 0;

        int count = 0;
        auto args = CommandLineToArgvW(GetCommandLineW(), &count);
        if (args && count >= 2 &&
            (std::wstring_view(args[1]) == L"--integration" || std::wstring_view(args[1]) == L"--register"))
        {
            std::vector<std::wstring> commandLine(args, args + count);
            LocalFree(args);
            UINT32 length = 0;
            setupResult = GetCurrentPackageFullName(&length, nullptr) == APPMODEL_ERROR_NO_PACKAGE
                              ? RunSetupCommand(options, commandLine)
                              : ERROR_NOT_SUPPORTED;
            return;
        }
        std::vector<std::wstring> verbs;
        if (args && count == 3 && std::wstring_view(args[1]) == L"browse")
            initial = args[2];
        else if (args && count >= 3)
            verbs.assign(args + 1, args + count);
        stack = args && count == 2 && std::wstring_view(args[1]) == L"--zyl-transfer-stack";
        if (args && count == 2 && !stack && focus.empty())
        {
            if (activation::Extract(options.profile, args[1]))
                verbs = {L"extract", args[1]};
            else
                initial = args[1];
        }
        if (args)
            LocalFree(args);

        if (!verbs.empty())
            command = std::make_unique<QuickTask>(verbs, options);
        else if (!initial.empty())
        {
            // Не задерживаем окно обращением к сетевому диску или облачному заполнителю.
            std::error_code ec;
            auto path = fs::absolute(initial, ec).lexically_normal();
            if (ec || path.native().starts_with(L"\\\\") || GetDriveTypeW(path.root_path().c_str()) != DRIVE_FIXED)
                return;
            auto attributes = GetFileAttributesW(path.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES ||
                (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_REPARSE_POINT)))
                return;
            auto lock = std::make_unique<Handle>(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (lock->value == INVALID_HANDLE_VALUE)
                return;
            early.lock = std::move(lock);
            early.Start(options.home, path, {}, 0, {}, 0, false);
            initial = path;
        }
    }
};
struct App : ui::ApplicationT<App, ui::Markup::IXamlMetadataProvider>
{
    ui::XamlTypeInfo::XamlControlsXamlMetaDataProvider provider;
    ui::Window window{nullptr};

    Startup &startup;
    explicit App(Startup &state) : startup(state)
    {
    }
    std::unique_ptr<Shell> view;

    auto GetXamlType(const winrt::Windows::UI::Xaml::Interop::TypeName &type)
    {
        return provider.GetXamlType(type);
    }
    auto GetXamlType(hstring const &name)
    {
        return provider.GetXamlType(name);
    }
    auto GetXmlnsDefinitions()
    {
        return provider.GetXmlnsDefinitions();
    }

    void OnLaunched(ui::LaunchActivatedEventArgs const &)
    {
        try
        {

            Resources().MergedDictionaries().Append(controls::XamlControlsResources{});

            window = ui::Window();
            window.Title(L"Zyl");
            if (startup.stack)
            {
                transfer::ShowStack(window, startup.options);
                return;
            }
            window.ExtendsContentIntoTitleBar(true);
            auto &options = startup.options;
            auto &initial = startup.initial;
            auto command = startup.command.get();
            auto root = ui::Markup::XamlReader::Load(winrt::hstring(LocalMarkup(Wide(ReadBytes(
                                                         options.home / (!command ? L"Main.xaml" : L"Command.xaml"))))))
                            .as<controls::Grid>();
            window.Content(root);
            window.SetTitleBar(root.FindName(L"Caption").as<controls::TitleBar>());
            HWND native{};
            winrt::check_hresult(window.as<IWindowNative>()->get_WindowHandle(&native));
            SetWindowSubclass(
                native,
                [](HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) -> LRESULT {
                    auto result = DefSubclassProc(h, msg, wp, lp);
                    if (msg == WM_GETMINMAXINFO)
                    {
                        auto &minimum = reinterpret_cast<MINMAXINFO *>(lp)->ptMinTrackSize;
                        minimum = {MulDiv(GetPropW(h, L"ZylCommand") ? 430 : 640, GetDpiForWindow(h), 96),
                                   MulDiv(GetPropW(h, L"ZylCommand") ? 220 : 480, GetDpiForWindow(h), 96)};
                    }
                    return result;
                },
                1, 0);
            MONITORINFO monitor{sizeof(monitor)};
            GetMonitorInfoW(MonitorFromWindow(native, MONITOR_DEFAULTTONEAREST), &monitor);
            auto area = monitor.rcWork;
            auto width = std::min<int>(area.right - area.left - 24, MulDiv(1320, GetDpiForWindow(native), 96));
            auto height = std::min<int>(area.bottom - area.top - 24, MulDiv(796, GetDpiForWindow(native), 96));
            window.AppWindow().MoveAndResize(
                {(area.left + area.right - width) / 2, (area.top + area.bottom - height) / 2, width, height});
            if (command)
            {
                auto dpi = GetDpiForWindow(native);
                width = MulDiv(498, dpi, 96);
                height = MulDiv(382, dpi, 96);
                SetPropW(native, L"ZylCommand", HANDLE(1));
                window.AppWindow().MoveAndResize({area.left + (area.right - area.left - width) / 2,
                                                  area.top + (area.bottom - area.top - height) / 2, width, height});
            }
            view = std::make_unique<Shell>(window, root, std::move(options), initial, command, &startup.early);
            if (!command)
                view->BindCenter(startup.focus, initial.empty());
            window.Activate();
        }
        catch (winrt::hresult_error const &e)
        {
            MessageBoxW(nullptr, e.message().c_str(), L"Zyl · WinUI 3", MB_ICONERROR);
            Exit();
        }
    }
};
} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    try
    {
        std::wstring target;
        if (transfer::ForwardAction(target))
            return 0;
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        INITCOMMONCONTROLSEX common{sizeof(common), ICC_WIN95_CLASSES | ICC_STANDARD_CLASSES | ICC_LINK_CLASS};
        InitCommonControlsEx(&common);
        winrt::check_hresult(OleInitialize(nullptr));
        Startup startup(std::move(target));
        if (startup.setupResult)
        {
            OleUninitialize();
            return *startup.setupResult;
        }
        if (startup.command && startup.command->Finished())
        {
            startup.command.reset();
            OleUninitialize();
            return 0;
        }
        winrt::check_hresult(WindowsAppRuntime_EnsureIsLoaded());
        winrt::com_ptr<App> app;
        ui::Application::Start([&](auto &&) {
            try
            {
                app = winrt::make_self<App>(startup);
            }
            catch (winrt::hresult_error const &ex)
            {
                MessageBoxW(nullptr, ex.message().c_str(), L"Zyl · WinUI 3", 0);
                ExitProcess(1);
            }
        });

        OleUninitialize();
        return 0;
    }
    catch (winrt::hresult_error const &e)
    {
        MessageBoxW(nullptr, e.message().c_str(), L"Zyl · Runtime", MB_ICONERROR);
        return 1;
    }
}
