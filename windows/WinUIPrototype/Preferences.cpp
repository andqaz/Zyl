// Личные параметры прототипа изолированы от установленного Zyl.
// Значения немедленно применяются к следующим заданиям общего ядра.
#include "../../shared/formats.h"
#include "../Desktop/Process.h"
#include "ArchiveActivation.h"
#include "Locale.h"
#include "Prompts.h"
#include "Shell.h"
#include "StartupFolder.h"

void Shell::Preferences()
{
    if (inSettings)
        return;
    if (!preferences)
    {
        auto panel =
            ui::Markup::XamlReader::Load(hstring(LocalMarkup(Wide(ReadBytes(options.home / L"Preferences.xaml")))))
                .as<controls::NavigationView>();
        panel.BackRequested([this](auto &&, auto &&) { LeavePreferences(); });
        panel.KeyDown([this](auto &&, ui::Input::KeyRoutedEventArgs const &e) {
            if (e.Key() == winrt::Windows::System::VirtualKey::Escape && !popup)
            {
                e.Handled(true);
                LeavePreferences();
            }
        });
        panel.SelectionChanged([](controls::NavigationView const &nav,
                                  controls::NavigationViewSelectionChangedEventArgs const &e) {
            if (!e.SelectedItem())
                return;
            auto selected = e.SelectedItem().as<controls::NavigationViewItem>();
            nav.Header(selected.Content());
            for (auto id : {L"GeneralPage", L"PackPage", L"ExtractPage", L"UpdatesPage"})
                nav.FindName(id).as<controls::StackPanel>().Visibility(winrt::unbox_value<hstring>(selected.Tag()) == id
                                                                           ? ui::Visibility::Visible
                                                                           : ui::Visibility::Collapsed);
            nav.FindName(L"SettingsScroll").as<controls::ScrollViewer>().ScrollToVerticalOffset(0);
        });
        panel.SelectedItem(panel.MenuItems().GetAt(0));
        auto write = [this](const wchar_t *key, int index) {
            auto file = options.profile / L"winui.ini";
            if (!WritePrivateProfileStringW(L"Zyl", key, std::to_wstring(index).c_str(), file.c_str()))
                Dialog(Tr(L"Не удалось сохранить настройки"), file.wstring());
        };
        std::error_code ec;
        fs::create_directories(options.profile, ec);
        auto language = panel.FindName(L"Language").as<controls::ComboBox>();
        for (const auto &entry : uiLanguages)
            language.Items().Append(winrt::box_value(hstring(entry.name)));
        const int initial = LanguageIndex(options);
        language.SelectedIndex(initial);
        auto hint = panel.FindName(L"Restart").as<controls::TextBlock>();
        hint.Text(options.text(L"LanguageRestart"));
        language.SelectionChanged([initial, write, hint](Object const &sender, auto &&) {
            int value = sender.as<controls::ComboBox>().SelectedIndex();
            if (value < 0)
                return;
            write(L"Language", value);
            hint.Visibility(value == int(initial) ? ui::Visibility::Collapsed : ui::Visibility::Visible);
        });
        auto details = panel.FindName(L"Details").as<controls::ToggleSwitch>();
        details.IsOn(infoVisible);
        details.Toggled(
            [this](Object const &sender, auto &&) { SetDetails(sender.as<controls::ToggleSwitch>().IsOn()); });
        BindStartupFolder(panel, hwnd, options.profile);
        BindUpdates(panel);
        auto scope = panel.FindName(L"Global").as<controls::ToggleSwitch>();
        scope.IsOn(wholeArchive);
        scope.Toggled([this, write](Object const &sender, auto &&) {
            wholeArchive = sender.as<controls::ToggleSwitch>().IsOn();
            write(L"WholeArchive", wholeArchive);
            if (!Disk() && !search.Text().empty())
                Refresh();
        });
        auto theme = panel.FindName(L"Theme").as<controls::ComboBox>();
        theme.SelectedIndex(options.theme);
        theme.SelectionChanged([this, write](Object const &sender, auto &&) {
            options.theme = sender.as<controls::ComboBox>().SelectedIndex();
            root.RequestedTheme(ui::ElementTheme(options.theme));
            write(L"Theme", options.theme);
        });
        auto choice = [panel, write](const wchar_t *id, std::vector<std::wstring> labels, int index,
                                     std::function<void(int)> apply = {}) {
            auto box = panel.FindName(id).as<controls::ComboBox>();
            for (auto &label : labels)
                box.Items().Append(winrt::box_value(hstring(label)));
            box.SelectedIndex(index);
            box.SelectionChanged([id, write, apply](Object const &sender, auto &&) {
                auto value = sender.as<controls::ComboBox>().SelectedIndex();
                if (value >= 0)
                {
                    if (apply)
                        apply(value);
                    write(id, value);
                }
            });
        };
        choice(L"Backdrop", {Tr(L"Никак"), L"Acrylic", L"Mica", L"Mica Alt"}, static_cast<int>(material),
               [this](int index) { ApplyMaterial(static_cast<Material>(index)); });
        std::vector<std::wstring> formats;
        for (auto &type : zylFormats)
            if (!_wcsicmp(type.role, L"edit") || !_wcsicmp(type.role, L"pack"))
                formats.emplace_back(type.ext);
        choice(L"Format", formats, options.format, [this](int value) { options.format = value; });
        choice(L"Level", {Tr(L"Быстрое"), Tr(L"Обычное"), Tr(L"Максимальное")}, options.level,
               [this](int v) { options.level = v; });
        std::vector<std::wstring> threads = {Tr(L"Автоматически"), L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8"};
        choice(L"Pack", threads, options.packThreads, [this](int v) { options.packThreads = v; });
        choice(L"Unpack", threads, options.extractThreads, [this](int v) { options.extractThreads = v; });
        choice(L"Conflict", {Tr(L"Спросить"), Tr(L"Заменить"), Tr(L"Пропустить"), Tr(L"Сохранить оба")},
               int(options.conflict), [this](int v) { options.conflict = ConflictAction(v); });
        choice(activation::setting, {Tr(L"Распаковать сразу"), Tr(L"Открыть в Zyl")},
               activation::Browse(options.profile));
        choice(L"Smart", {Tr(L"Всегда создавать"), Tr(L"Не создавать для одного файла")}, options.smart,
               [this](int v) { options.smart = v != 0; });
        root.Children().Append(panel);
        preferences = panel;
    }
    inSettings = true;
    item<controls::Grid>(L"Body").Visibility(ui::Visibility::Collapsed);
    Panels();
    preferences.Visibility(ui::Visibility::Visible);
    if (updateTimer)
        updateTimer.Start();
    preferences.SelectedItem().as<controls::NavigationViewItem>().Focus(ui::FocusState::Programmatic);
}

void Shell::LeavePreferences()
{
    if (updateTimer)
        updateTimer.Stop();
    inSettings = false;
    preferences.Visibility(ui::Visibility::Collapsed);
    item<controls::Grid>(L"Body").Visibility(ui::Visibility::Visible);
    Panels();
    item<controls::Button>(L"Settings").Focus(ui::FocusState::Programmatic);
}

void Shell::SetDetails(bool enabled)
{
    if (infoVisible == enabled)
        return;
    std::error_code error;
    fs::create_directories(options.profile, error);
    if (error || !WritePrivateProfileStringW(L"Zyl", L"Details", enabled ? L"1" : L"0",
                                             (options.profile / L"winui.ini").c_str()))
        Dialog(Tr(L"Ошибка"), Tr(L"Не удалось сохранить настройки"));
    infoVisible = enabled;
    if (preferences)
        preferences.FindName(L"Details").as<controls::ToggleSwitch>().IsOn(enabled);
    Panels();
    Inspect();
}
