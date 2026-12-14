// Диалог выбора исходного файла или папки и формата нового архива.
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
namespace Zyl.Desktop;

internal static class CreateDialog
{
    internal static async Task<string?> Show(Window parent, FrameworkElement root, string? source)
    {
        // Начальные значения берутся из сохранённых настроек.
        var preferences = Preferences.Read();
        // Содержимое диалога объединяет источник, формат и пароль.
        var panel = new StackPanel { Spacing = 12, MinWidth = 350 };
        // Путь выбранного файла или папки показывается пользователю.
        var path = Ui.Label(source ?? Text.Get("Select")); panel.Children.Add(path);
        // Выбор файла и папки объединён в один ряд.
        var actions = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 }; panel.Children.Add(actions);
        // Выбор формата определяет расширение результата.
        var format = new ComboBox { Header = Text.Get("Format"), ItemsSource = new[] { "ZIP", "7z" }, SelectedIndex = preferences.Format, HorizontalAlignment = HorizontalAlignment.Stretch }; panel.Children.Add(format);
        // Пустое поле означает создание без шифрования.
        var password = new PasswordBox { Header = Text.Get("OptionalPassword") }; panel.Children.Add(password);
        // Путь результата вычисляется относительно выбранного источника.
        var dest = Ui.Label(""); panel.Children.Add(dest);
        // Выходной путь уточняется после выбора формата.
        string? output = null;
        // Модальное окно связано с текущей темой владельца.
        var dialog = new ContentDialog { XamlRoot = root.XamlRoot, RequestedTheme = root.ActualTheme, Title = Text.Get("NewArchive"), Content = panel, PrimaryButtonText = Text.Get("Create"), CloseButtonText = Text.Get("Cancel") };

        void Update()
        {
            dialog.IsPrimaryButtonEnabled = source != null; if (source == null) return; path.Text = source;
            // Базовое имя источника определяет имя архива.
            var leaf = Directory.Exists(source) ? Path.GetFileName(Path.TrimEndingDirectorySeparator(source)) : Path.GetFileNameWithoutExtension(source);
            // По умолчанию результат создаётся рядом с источником.
            var dir = Path.GetDirectoryName(source); if (dir == null) { dialog.IsPrimaryButtonEnabled = false; return; }
            output = Engine.FreePath(Path.Combine(dir, leaf + (format.SelectedIndex == 0 ? ".zip" : ".7z"))); dest.Text = output;
        }

        // Значение сохраняется перед закрытием диалога.
        async Task Pick(bool folder) { var value = await Ui.Pick(parent, folder); if (value != null) { source = value; Update(); } }
        actions.Children.Add(Ui.Action("PickFile", Symbol.Document, async (_, _) => await Pick(false)));
        actions.Children.Add(Ui.Action("PickFolder", Symbol.Folder, async (_, _) => await Pick(true)));
        format.SelectionChanged += (_, _) => Update(); Update();
        if (await dialog.ShowAsync() != ContentDialogResult.Primary || source == null || output == null) return null;
        // Для пустого пароля шифрование не запрашивается.
        var pass = password.Password;
        return await NativeProgress.Run(parent, "create", source, output, pass);
    }
}
