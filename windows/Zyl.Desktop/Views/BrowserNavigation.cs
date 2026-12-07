// Встроенная навигация WinUI между архивом и настройками сохраняет открытую папку и выбранную запись.
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
namespace Zyl.Desktop;

internal sealed partial class BrowserWindow
{
    // Контейнер переключает просмотр и настройки в одном окне.
    private readonly NavigationView navigation = new()
    {
        PaneDisplayMode = NavigationViewPaneDisplayMode.Auto,
        CompactModeThresholdWidth = 580,
        ExpandedModeThresholdWidth = 920,
        OpenPaneLength = 190,
        PaneTitle = "Zyl",
        IsBackButtonVisible = NavigationViewBackButtonVisible.Collapsed,
        IsSettingsVisible = false
    };
    // Элемент навигации возвращает к текущему архиву.
    private readonly NavigationViewItem archivePage = new() { Icon = new SymbolIcon(Symbol.Folder) };
    // Параметры доступны из общей навигации.
    private readonly NavigationViewItem settingsPage = new() { Icon = new SymbolIcon(Symbol.Setting) };

    private void BuildNavigation()
    {
        navigation.RequestedTheme = Preferences.Read().WindowTheme;
        navigation.MenuItems.Add(archivePage);
        navigation.FooterMenuItems.Add(settingsPage);
        navigation.SelectionChanged += (_, e) => ShowPage(ReferenceEquals(e.SelectedItem, settingsPage));
        navigation.SelectedItem = archivePage;
        Content = navigation;
        RefreshLanguage();
    }

    private void RefreshLanguage()
    {
        archivePage.Content = Text.Get("Archive"); settingsPage.Content = Text.Get("Settings");
        navigation.Language = Text.Language;
        foreach (var translate in translations) translate();
        status.Text = "";
        Render();
        ShowPage(ReferenceEquals(navigation.SelectedItem, settingsPage));
    }

    private void ShowPage(bool settings)
    {
        navigation.Content = settings ? new SettingsView(RefreshLanguage, theme => navigation.RequestedTheme = theme) : root;
        Title = (settings ? Text.Get("Settings") : archive == null ? Text.Get("Archive") : Path.GetFileName(archive)) + " — Zyl";
    }
}
