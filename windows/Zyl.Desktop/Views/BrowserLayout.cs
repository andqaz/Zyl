// Рабочее пространство архива: стартовые действия, навигация по папкам, поиск и команды для выбранной записи.
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Markup;
using Windows.ApplicationModel.DataTransfer;
using Windows.Storage;
using Windows.System;
namespace Zyl.Desktop;

internal sealed partial class BrowserWindow
{
    internal sealed record Row(string Path, string Name, bool Folder, Member? Entry, string Detail, string Glyph);
    // Обработчики обновляют уже созданные контролы после смены языка.
    private readonly List<Action> translations = [];
    // Группа видима, пока в окне открыт архив.
    private readonly List<FrameworkElement> archiveControls = [];
    // Главные действия показываются при пустом сеансе.
    private readonly StackPanel welcome = new() { Spacing = 16, VerticalAlignment = VerticalAlignment.Center, HorizontalAlignment = HorizontalAlignment.Center };
    // Пустая папка и пустой результат поиска получают разные подписи.
    private readonly TextBlock empty = new() { HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center, Opacity = 0.7 };

    private void Place(FrameworkElement element, int row, bool archiveOnly = true)
    {
        Grid.SetRow(element, row); root.Children.Add(element); if (archiveOnly) archiveControls.Add(element);
    }

    private AppBarButton Command(CommandBar bar, string key, Symbol icon, Func<Task> action)
    {
        // Команда панели связывает символ, перевод и обработчик.
        var button = new AppBarButton { Icon = new SymbolIcon(icon) };
        translations.Add(() => { button.Label = Text.Get(key); ToolTipService.SetToolTip(button, button.Label); });
        button.Click += async (_, _) => await Guard(action); bar.PrimaryCommands.Add(button); return button;
    }

    private void Build()
    {
        foreach (var height in new[] { GridLength.Auto, GridLength.Auto, GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto })
            root.RowDefinitions.Add(new() { Height = height });
        // Заголовок перевычисляется при смене языка.
        var title = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 14 };
        artwork.Width = 46; artwork.Height = 46; title.Children.Add(artwork);
        // Здесь хранятся ключи подписей интерфейса.
        var names = new StackPanel { VerticalAlignment = VerticalAlignment.Center }; names.Children.Add(heading); names.Children.Add(breadcrumb);
        breadcrumb.Opacity = .72; title.Children.Add(names); Place(title, 0);
        // Панель разделяет основные действия и меню переполнения.
        var toolbar = new CommandBar { DefaultLabelPosition = CommandBarDefaultLabelPosition.Right, IsDynamicOverflowEnabled = true };
        Place(toolbar, 1);
        // Строка навигации показывает текущую виртуальную папку. Индекс сохраняет порядок колонок или команд.
        up = Command(toolbar, "Up", Symbol.Up, () => { var path = folder.TrimEnd('/'); var i = path.LastIndexOf('/'); folder = i < 0 ? "" : path[..(i + 1)]; search.Text = ""; Render(); return Task.CompletedTask; });
        openFile = Command(toolbar, "OpenFile", Symbol.OpenFile, OpenSelected);
        save = Command(toolbar, "Save", Symbol.Save, SaveSelected);
        extract = Command(toolbar, "Extract", Symbol.Download, async () => { await NativeProgress.Run(this, "extract", archive!); });
        // Открытие и создание доступны также в меню дополнительных команд.
        var moreOpen = Command(toolbar, "Open", Symbol.Folder, OpenArchive);
        // Команда создания остаётся доступной, когда основная панель занята действиями над архивом.
        var moreCreate = Command(toolbar, "Create", Symbol.Add, () => Create(null));
        foreach (var item in new[] { moreOpen, moreCreate }) { toolbar.PrimaryCommands.Remove(item); toolbar.SecondaryCommands.Add(item); }
        search.Width = 175; toolbar.Content = search; search.TextChanged += (_, _) => Render(); translations.Add(() => search.PlaceholderText = Text.Get("Search"));
        Place(busy, 2, false);
        // Тематическая карточка сохраняет системные цвета.
        var surface = (Border)XamlReader.Load("""<Border xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Background="{ThemeResource CardBackgroundFillColorDefaultBrush}" BorderBrush="{ThemeResource CardStrokeColorDefaultBrush}" BorderThickness="1" CornerRadius="8" Padding="6"/>""");
        surface.Child = list; Place(surface, 3); Place(empty, 3, false);
        list.ItemTemplate = (DataTemplate)XamlReader.Load("""
            <DataTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">
              <Grid Padding="4,7" ColumnSpacing="14"><Grid.ColumnDefinitions><ColumnDefinition Width="28"/><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
                <FontIcon Glyph="{Binding Glyph}" FontSize="18" Foreground="{ThemeResource AccentTextFillColorPrimaryBrush}"/>
                <TextBlock Grid.Column="1" Text="{Binding Name}" TextTrimming="CharacterEllipsis" VerticalAlignment="Center"/>
                <TextBlock Grid.Column="2" Text="{Binding Detail}" Opacity="0.68" VerticalAlignment="Center"/>
              </Grid></DataTemplate>
            """);
        list.ItemContainerStyle = new Style(typeof(ListViewItem)) { Setters = { new Setter(Control.HorizontalContentAlignmentProperty, HorizontalAlignment.Stretch) } };
        list.SelectionChanged += (_, _) => RefreshButtons(); list.DoubleTapped += async (_, _) => await Guard(OpenSelected);
        list.KeyDown += async (_, e) => { if (e.Key == VirtualKey.Enter) { e.Handled = true; await Guard(OpenSelected); } };

        BuildWelcome(); Place(status, 4, false);
        root.AllowDrop = true;
        root.DragOver += (_, e) => e.AcceptedOperation = e.DataView.Contains(StandardDataFormats.StorageItems) ? DataPackageOperation.Copy : DataPackageOperation.None;
        root.Drop += async (_, e) =>
        {
            if (!e.DataView.Contains(StandardDataFormats.StorageItems)) return;
            if ((await e.DataView.GetStorageItemsAsync()).FirstOrDefault() is StorageFile file && (file.FileType.Equals(".zip", StringComparison.OrdinalIgnoreCase) || file.FileType.Equals(".7z", StringComparison.OrdinalIgnoreCase)))
                await Guard(() => Load(file.Path));
        };
        foreach (var action in translations) action(); Render();
    }

    private void BuildWelcome()
    {
        // Значок программы загружается из поставляемых ресурсов.
        var image = new Image
        {
            Width = 88,
            Height = 88,
            HorizontalAlignment = HorizontalAlignment.Center,
            Source = new Microsoft.UI.Xaml.Media.Imaging.BitmapImage(new Uri(Path.Combine(AppContext.BaseDirectory, "Assets", "Zyl.png")))
        };
        welcome.Children.Add(image);
        // Заголовок перевычисляется при смене языка.
        var title = Ui.Label("", 28); title.HorizontalAlignment = HorizontalAlignment.Center; welcome.Children.Add(title);
        // Подсказка описывает доступное действие перетаскивания.
        var hint = Ui.Label(""); hint.Opacity = .7; hint.HorizontalAlignment = HorizontalAlignment.Center; welcome.Children.Add(hint);
        // Основные кнопки центрируются одной группой.
        var actions = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Center, Spacing = 10, Margin = new Thickness(0, 4, 0, 0) };
        // Главное действие использует акцентную кнопку.
        var open = (Button)XamlReader.Load("""<Button xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Style="{ThemeResource AccentButtonStyle}"/>""");
        // Команда создания доступна до открытия архива.
        open.Click += async (_, _) => await Guard(OpenArchive); var create = new Button(); create.Click += async (_, _) => await Guard(() => Create(null));
        actions.Children.Add(open); actions.Children.Add(create); welcome.Children.Add(actions);
        translations.Add(() => { title.Text = Text.Get("Choose"); hint.Text = Text.Get("DropArchive"); open.Content = Text.Get("Open"); create.Content = Text.Get("Create"); });
        Grid.SetRowSpan(welcome, 4); Place(welcome, 0, false);
    }
}
