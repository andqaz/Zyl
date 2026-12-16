// Связывает XAML с командами окна, темами, поиском и навигацией по архиву.
#include "Shell.h"
#include "../Desktop/ArchiveDrop.h"
#include "../Desktop/Process.h"
#include "CommandPage.h"
#include "Locale.h"
#include "StartupFolder.h"
#include <shlobj.h>
#include <shlwapi.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.DragDrop.h>

namespace
{
wf::Uri LocalUri(const fs::path &path)
{
    wchar_t url[4096];
    DWORD length = ARRAYSIZE(url);
    winrt::check_hresult(UrlCreateFromPathW(path.c_str(), url, &length, 0));
    return wf::Uri(url);
}

void WindowIcon(ui::Window const &window, controls::Grid const &root, const fs::path &home)
{
    window.AppWindow().SetIcon((home / L"Assets/Zyl.ico").wstring());
    controls::BitmapIconSource icon;
    icon.UriSource(LocalUri(home / L"Assets/Zyl.png"));
    icon.ShowAsMonochrome(false);
    root.FindName(L"Caption").as<controls::TitleBar>().IconSource(icon);
}
} // namespace

Shell::Shell(ui::Window w, controls::Grid layout, Options preferences, fs::path initial, QuickTask *command,
             CatalogRead *early)
    : window(w), root(layout), list(nullptr), search(nullptr), options(std::move(preferences))
{
    winrt::check_hresult(window.as<IWindowNative>()->get_WindowHandle(&hwnd));
    WindowIcon(window, root, options.home);
    root.RequestedTheme(ui::ElementTheme(options.theme));
    InitAppearance();
    SetPropW(hwnd, L"ZylShell", this);
    if (command)
    {
        // Короткие вопросы не должны оставлять пустое пространство под полем пароля.
        item<controls::ContentControl>(L"TaskBody").SizeChanged([this](auto &&, ui::SizeChangedEventArgs const &e) {
            if (e.NewSize().Height <= 0 || IsZoomed(hwnd))
                return;
            auto size = window.AppWindow().Size();
            auto height = MulDiv(int(std::clamp(e.NewSize().Height + 184.f, 242.f, 480.f)), GetDpiForWindow(hwnd), 96);
            if (abs(size.Height - height) > 2)
                window.AppWindow().Resize({size.Width, height});
        });
        window.AppWindow().Closing([](auto &&, winrt::Microsoft::UI::Windowing::AppWindowClosingEventArgs const &args) {
            args.Cancel(true);
            CommandPage::Cancel();
        });
        root.Loaded([this, command](auto &&, auto &&) {
            root.DispatcherQueue().TryEnqueue([this, command] {
                RunCommand(*command);
                window.Close();
                ui::Application::Current().Exit();
            });
        });
        return;
    }
    list = item<controls::ListView>(L"Rows");
    search = item<controls::AutoSuggestBox>(L"Search");
    wholeArchive = GetPrivateProfileIntW(L"Zyl", L"WholeArchive", 0, (options.profile / L"winui.ini").c_str()) != 0;
    infoVisible = GetPrivateProfileIntW(L"Zyl", L"Details", 1, (options.profile / L"winui.ini").c_str()) != 0;
    Connect();
    InitUpdates();
    if (initial.empty())
        Browse(StartupFolder(options.profile));
    else if (fs::is_directory(initial))
        Browse(initial);
    else
    {
        directory = fs::absolute(initial).parent_path();
        // Ошибку открытия можно показать лишь после подключения XAML к окну.
        if (early && early->lock)
            Open(initial, {}, 0, {}, {}, early);
        else
            root.Loaded([this, initial](auto &&, auto &&) { Open(initial); });
    }
}

void Shell::Connect()
{
#ifdef ZYL_TEST_ASYNC_TRANSFERS
#include "../tests/winui_async.inc"
#endif
    BindPlaces();
    BindHistory();
    BindDividers();
    BindActions();
    BindSearch();
    BindComposer();
    // После серии переходов даём WinUI время освободить контейнеры.
    // Возвращаем только свободные страницы, не вытесняем рабочий набор.
    releaseMemory.Interval(std::chrono::seconds(2));
    releaseMemory.Tick([this](auto &&, auto &&) {
        if (loading || packing || busy || reading)
            return;
        releaseMemory.Stop();
        HEAP_OPTIMIZE_RESOURCES_INFORMATION settings{HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION, 0};
        if (!HeapSetInformation(nullptr, HeapOptimizeResources, &settings, sizeof(settings)))
            OutputDebugStringW(L"Zyl: HeapOptimizeResources failed");
    });
    timer.Interval(std::chrono::milliseconds(10));
    timer.Tick([this](auto &&, auto &&) { Tick(); });
    root.Loaded([this](auto &&, auto &&) { SetPropW(hwnd, L"ZylLoaded", HANDLE(1)); });
    list.ContainerContentChanging(
        [this](auto &&, controls::ContainerContentChangingEventArgs const &e) { Prepare(e); });
    list.DoubleTapped([this](auto &&, auto &&) { Enter(); });
    list.PreviewKeyDown([this](auto &&, ui::Input::KeyRoutedEventArgs const &e) {
        if (e.Key() == winrt::Windows::System::VirtualKey::Enter ||
            e.Key() == winrt::Windows::System::VirtualKey::Space)
        {
            e.Handled(true);
            if (!e.KeyStatus().WasKeyDown)
                Enter();
        }
    });
    root.SizeChanged([this](auto &&, auto &&) {
        auto pane = item<controls::Grid>(L"Inspector");
        bool hidden = pane.Visibility() == ui::Visibility::Collapsed;
        Panels();
        if (hidden && pane.Visibility() == ui::Visibility::Visible)
            Inspect();
    });
    list.SelectionChanged([this](auto &&, auto &&) { Inspect(); });
    item<controls::Button>(L"Reload").Click([this](auto &&, auto &&) {
        LoadPlaces();
        if (Disk())
            Browse(directory);
        else if (catalog && !loading && !busy && !reading && CanLeave())
            Open(archive, session.password, session.codePage, parents, folder);
    });
    item<controls::Button>(L"Preview").Click([this](auto &&, auto &&) { Preview(); });
    item<controls::Button>(L"RevealArchive").Click([this](auto &&, auto &&) {
        Guard([this] {
            // Вложенные архивы открываются из временных копий. Показываем исходный файл на диске.
            const auto path = fs::absolute(parents.empty() ? archive : parents.front());
            PIDLIST_ABSOLUTE id = nullptr;
            winrt::check_hresult(SHParseDisplayName(path.c_str(), nullptr, &id, 0, nullptr));
            const auto result = SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
            CoTaskMemFree(id);
            winrt::check_hresult(result);
        });
    });
    for (auto id : {L"ShowPreview", L"OpenTextPreview"})
        item<controls::Button>(id).Click([this](auto &&, auto &&) { Enter(); });
    item<controls::Button>(L"Copy").Click([this](auto &&, auto &&) {
        using namespace winrt::Windows::ApplicationModel::DataTransfer;
        if (!visible || size_t(list.SelectedIndex()) >= visible->rows.size())
            return;
        const auto &e = visible->rows[list.SelectedIndex()];
        DataPackage data;
        data.SetText(Disk() ? (directory / e.name).wstring() : e.folder ? visible->prefix + e.name : e.name);
        Clipboard::SetContent(data);
        Clipboard::Flush();
    });
    using Toggle = controls::Primitives::ToggleButton;
    item<controls::AppBarToggleButton>(L"Pane").Click([this](auto &&, auto &&) { SetDetails(!infoVisible); });
    item<Toggle>(L"InfoTab").Click([this](auto &&, auto &&) {
        previewTab = false;
        Inspect();
    });
    item<Toggle>(L"ViewTab").Click([this](auto &&, auto &&) {
        previewTab = true;
        Inspect();
    });
    item<controls::BreadcrumbBar>(L"Path").ItemClicked(
        [this](auto &&, controls::BreadcrumbBarItemClickedEventArgs const &e) {
            if (!visible || loading)
                return;
            if (Disk())
            {
                if (size_t(e.Index()) < crumbs.size())
                    Browse(crumbs[e.Index()]);
                return;
            }
            std::wstring prefix;
            int index = 0;
            for (const auto &part : fs::path(visible->prefix))
            {
                if (index++ >= e.Index())
                    break;
                prefix += part.wstring() + L"/";
            }
            Navigate(prefix);
        });
    // BreadcrumbBar перестраивает контейнеры. Обновляем их после прохода компоновки.
    item<controls::Border>(L"Address").SizeChanged([this](auto &&, auto &&) {
        root.DispatcherQueue().TryEnqueue([this] {
            if (visible && !Disk() && !inSettings)
                ArchiveAddress();
        });
    });
    item<controls::Button>(L"Open").Click(
        [this](auto &&, auto &&) { Guard([this] { OpenNew(Pick(hwnd, false, true)); }); });
    item<controls::Button>(L"BrowseFolder").Click([this](auto &&, auto &&) {
        Guard([this] {
            auto path = Pick(hwnd, true, false);
            if (!path.empty() && CanLeave())
                Browse(path);
        });
    });
    item<controls::Button>(L"Create").Click([this](auto &&, auto &&) { Guard([this] { Create(); }); });
    item<controls::Button>(L"Extract").Click([this](auto &&, auto &&) { CommandAction(L"Extract"); });
    item<controls::Button>(L"Up").Click([this](auto &&, auto &&) {
        if (loading)
            return;
        if (Disk())
        {
            if (directory == directory.root_path())
                item<controls::Button>(L"Drives").Flyout().ShowAt(item<controls::Button>(L"Drives"));
            else
                Browse(directory.parent_path());
            return;
        }
        if (folder.empty() && parents.empty())
        {
            if (!busy && !reading && CanLeave())
                Browse(directory);
            return;
        }
        if (folder.empty())
        {
            if (!parents.empty())
            {
                auto previous = parents.back();
                auto chain = parents;
                chain.pop_back();
                Open(previous, {}, 0, std::move(chain));
            }
            return;
        }
        folder.pop_back();
        folder.resize(folder.find_last_of(L'/') + 1);
        reset = true;
        CloseSearch();
        reset = false;
        Refresh();
    });
    for (int i = 0; i < 3; ++i)
    {
        const wchar_t *ids[] = {L"NameOrder", L"TypeOrder", L"SizeOrder"};
        item<controls::Button>(ids[i]).Click([this, i](auto &&, auto &&) {
            if (loading)
                return;
            reverse = column == i && !reverse;
            column = i;
            const wchar_t *names[] = {Tr(L"Имя"), Tr(L"Тип"), Tr(L"Размер")};
            int j = 0;
            for (auto id : {L"NameOrder", L"TypeOrder", L"SizeOrder"})
            {
                std::wstring label = names[j];
                if (j++ == column)
                    label += reverse ? L"   ↓" : L"   ↑";
                item<controls::Button>(id).Content(winrt::box_value(hstring(label)));
            }
            Refresh();
        });
    }
    auto settings = [this](auto &&, auto &&) { Guard([this] { Preferences(); }); };
    item<controls::Button>(L"Settings").Click(settings);
    auto help = [this](auto &&, auto &&) {
        auto path = options.home / L"Help" / (Wide(options.language) + L".html");
        if (!fs::exists(path))
            path = options.home / L"Help/en.html";
        if ((INT_PTR)ShellExecuteW(hwnd, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32)
            Dialog(Tr(L"Справка"), path.wstring());
    };
    item<controls::Button>(L"Help").Click(help);
    item<controls::Button>(L"About").Click([this](auto &&, auto &&) { Guard([this] { About(); }); });
    root.AllowDrop(true);
    root.DragOver([this](auto &&, ui::DragEventArgs const &e) {
        using namespace winrt::Windows::ApplicationModel::DataTransfer;
        if (CanDropFiles() && e.DataView().Contains(StandardDataFormats::StorageItems()) &&
            !e.DataView().Properties().HasKey(L"Zyl.Source"))
        {
            e.AcceptedOperation(DataPackageOperation::Copy);
            e.Handled(true);
        }
    });
    root.Drop([this](auto &&, ui::DragEventArgs const &e) {
        if (CanDropFiles() && !e.DataView().Properties().HasKey(L"Zyl.Source"))
        {
            e.Handled(true);
            Drop(e);
        }
    });
}

bool Shell::CanDropFiles() const
{
    return !inSettings && !popup && !packing && !busy && !loading && !reading && (composer || Disk() || Editable());
}

winrt::fire_and_forget Shell::Drop(ui::DragEventArgs args)
{
    const auto destination = archive;
    const auto prefix = folder;
    auto deferral = args.GetDeferral();
    try
    {
        auto files = co_await args.DataView().GetStorageItemsAsync();
        std::vector<std::wstring> paths;
        for (auto file : files)
            if (!file.Path().empty())
                paths.emplace_back(file.Path());
        // Guard сам устанавливает busy. Проверяем назначение до входа в него.
        if (!paths.empty() && CanDropFiles() && archive == destination && folder == prefix)
            Guard([&] {
                if (composer)
                    Create(paths);
                else if (Editable())
                    Add(paths);
                else if (paths.size() == 1 && fs::is_regular_file(paths.front()) && IsDroppedArchive(paths.front()))
                    OpenNew(paths.front());
                else
                    Create(paths);
            });
    }
    catch (const winrt::hresult_error &e)
    {
        Dialog(Tr(L"Открытие архива"), e.message());
    }
    deferral.Complete();
}

void Shell::Dialog(std::wstring_view title, std::wstring_view message, bool large)
{
    if (popup)
        return;
    auto panel =
        ui::Markup::XamlReader::Load(hstring(Wide(ReadBytes(options.home / L"Dialog.xaml")))).as<controls::Grid>();
    panel.FindName(L"Message").as<controls::TextBlock>().Text(hstring(message));
    ShowDialog(title, panel, large);
}

void Shell::About()
{
    if (popup)
        return;
    auto panel =
        ui::Markup::XamlReader::Load(hstring(Wide(ReadBytes(options.home / L"About.xaml")))).as<controls::StackPanel>();
    panel.FindName(L"Logo").as<controls::Image>().Source(
        ui::Media::Imaging::BitmapImage(LocalUri(options.home / L"Assets/Zyl.png")));
    panel.FindName(L"Description").as<controls::TextBlock>().Text(options.text(L"AboutInfo"));
    panel.FindName(L"Version").as<controls::TextBlock>().Text(VersionCaption());
    panel.FindName(L"License").as<controls::HyperlinkButton>().Content(winrt::box_value(hstring(options.text(L"AboutLicense"))));
    auto website = panel.FindName(L"Website").as<controls::HyperlinkButton>();
    website.Content(winrt::box_value(hstring(options.text(L"ProjectWebsite"))));
    std::wstring page = L"https://andqaz.github.io/Zyl/";
    if (options.language == "kk")
        page += L"kk.html";
    else if (options.language != "ru")
        page += L"en.html";
    website.NavigateUri(wf::Uri(page));
    ShowDialog(options.text(L"About"), panel);
}

void Shell::ShowDialog(std::wstring_view title, const ui::FrameworkElement &panel, bool large)
{
    controls::ContentDialog dialog;
    dialog.XamlRoot(root.XamlRoot());
    dialog.RequestedTheme(root.RequestedTheme());
    dialog.Title(winrt::box_value(hstring(title)));
    dialog.Content(panel);
    dialog.CloseButtonText(Tr(L"Закрыть"));
    if (large)
    {
        dialog.FullSizeDesired(true);
        dialog.PreviewKeyDown([this](auto &&, ui::Input::KeyRoutedEventArgs const &args) {
            if (args.Key() == winrt::Windows::System::VirtualKey::Space && popup &&
                !args.OriginalSource().try_as<controls::ComboBox>())
            {
                args.Handled(true);
                if (!args.KeyStatus().WasKeyDown)
                    popup.Hide();
            }
        });
    }
    dialog.Closed([this](auto &&, auto &&) {
        popup = nullptr;
        if (std::exchange(closeRequested, false))
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
    });
    dialog.ShowAsync();
    popup = dialog;
}
