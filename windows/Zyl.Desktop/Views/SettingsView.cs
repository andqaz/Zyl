// Настройки Проводника и оформления. Параметры показываются в контексте команды и сохраняются при изменении.
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Markup;
using Windows.System;
namespace Zyl.Desktop;

internal sealed class SettingsView : UserControl
{
    // Параметры остаются доступными при уменьшении ширины окна.
    private readonly StackPanel body = new() { Spacing = 14, MaxWidth = 840, Margin = new Thickness(28, 18, 28, 24) };
    // Текущая группа принимает элементы одного раздела.
    private StackPanel group = null!;

    internal SettingsView(Action refresh, Action<ElementTheme> applyTheme)
    {
        // Начальные значения читаются из профиля пользователя.
        var options = Preferences.Read();
        // Нулевой индекс оставлен для автоматического числа потоков.
        var counts = Enumerable.Range(1, 8).Select(n => n.ToString()).Prepend(Text.Get("Auto")).ToArray();
        // Вертикальная прокрутка сохраняет доступ к последним настройкам.
        var scroll = new ScrollViewer { Content = body, HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled };
        Content = scroll;
        body.Children.Add(Ui.Label(Text.Get("Settings"), 28));
        Card("PackDefaults", Symbol.NewFolder, "PackHint");
        Choice("Format", ["ZIP", "7z"], options.Format, i => (Preferences.Read() with { Format = i }).Save());
        Choice("Level", [Text.Get("Fast"), Text.Get("Normal"), Text.Get("Maximum")], options.Level, i => (Preferences.Read() with { Level = i }).Save());
        Threads(counts, options.PackThreads, i => (Preferences.Read() with { PackThreads = i }).Save());
        Card("ExtractDefaults", Symbol.Download, "ExtractHint");
        // Флаг определяет поведение при единственной корневой папке.
        var smart = new ToggleSwitch
        {
            Header = Text.Get("Destination"),
            IsOn = options.SmartRoot,
            OnContent = Text.Get("UseArchiveRoot"),
            OffContent = Text.Get("UseArchiveName")
        };
        smart.Toggled += (_, _) => (Preferences.Read() with { SmartRoot = smart.IsOn }).Save();
        group.Children.Add(smart);
        Threads(counts, options.ExtractThreads, i => (Preferences.Read() with { ExtractThreads = i }).Save());
        // Выбор системных ассоциаций выполняет сама Windows.
        var defaults = new HyperlinkButton { Content = Text.Get("ChooseDefault"), Padding = new Thickness(0, 4, 0, 4), HorizontalAlignment = HorizontalAlignment.Left };
        defaults.Click += async (_, _) => { ShellIntegration.Register(); if (!await Launcher.LaunchUriAsync(new Uri("ms-settings:defaultapps?registeredAppUser=Zyl"))) await Launcher.LaunchUriAsync(new Uri("ms-settings:defaultapps")); };
        group.Children.Add(defaults);
        Card("Appearance", Symbol.Setting);
        // Снимок изменённых настроек можно применить к окну после сохранения.
        Choice("Theme", [Text.Get("SystemTheme"), Text.Get("Light"), Text.Get("Dark")], options.Theme, i => { var value = Preferences.Read() with { Theme = i }; value.Save(); applyTheme(value.WindowTheme); });
        // Порядок кодов совпадает с порядком видимых языков.
        string[] codes = ["ru", "kk", "en"];
        Choice("Language", ["Русский", "Қазақша", "English"], Array.IndexOf(codes, Text.Language), i => { Text.Set(codes[i]); if (ShellIntegration.Registered) ShellIntegration.Register(); refresh(); });
    }

    private void Card(string title, Symbol icon, string? description = null)
    {
        // Контейнер использует ресурсы текущей темы.
        var card = (Border)XamlReader.Load("""<Border xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Background="{ThemeResource CardBackgroundFillColorDefaultBrush}" BorderBrush="{ThemeResource CardStrokeColorDefaultBrush}" CornerRadius="8" BorderThickness="1" Padding="18,14"/>""");
        group = new StackPanel { Spacing = 10 }; card.Child = group; body.Children.Add(card);
        // Название группы и значок размещаются вместе.
        var heading = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10 };
        heading.Children.Add(new SymbolIcon(icon)); heading.Children.Add(Ui.Label(Text.Get(title), 18)); group.Children.Add(heading);
        // Необязательный текст поясняет назначение раздела.
        if (description != null) { var hint = Ui.Label(Text.Get(description)); hint.Opacity = .7; group.Children.Add(hint); }
    }

    private void Threads(string[] options, int index, Action<int> changed)
    {
        // Метка и контрол настройки занимают одну строку.
        var row = Picker("Workers", options, index, changed);
        // Дополнительные параметры раскрываются по запросу.
        var expander = new Expander { Header = Text.Get("Advanced"), HorizontalAlignment = HorizontalAlignment.Stretch, HorizontalContentAlignment = HorizontalAlignment.Stretch, Content = row };
        group.Children.Add(expander);
    }

    private void Choice(string key, string[] options, int index, Action<int> changed) => group.Children.Add(Picker(key, options, index, changed));

    private static Grid Picker(string key, string[] options, int index, Action<int> changed)
    {
        // Метка и контрол настройки занимают одну строку.
        var row = new Grid { ColumnSpacing = 12 };
        row.ColumnDefinitions.Add(new() { Width = new GridLength(1, GridUnitType.Star) }); row.ColumnDefinitions.Add(new() { Width = GridLength.Auto });
        // Локализованное имя расположено рядом с контролом.
        var label = Ui.Label(Text.Get(key)); label.VerticalAlignment = VerticalAlignment.Center; row.Children.Add(label);
        // Сохраняется индекс выбранного варианта.
        var box = new ComboBox { ItemsSource = options, SelectedIndex = index, MinWidth = 154 };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetLabeledBy(box, label);
        Grid.SetColumn(box, 1); row.Children.Add(box);
        box.SelectionChanged += (_, _) => { if (box.SelectedIndex >= 0) changed(box.SelectedIndex); };
        return row;
    }
}
