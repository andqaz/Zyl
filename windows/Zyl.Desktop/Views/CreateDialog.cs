// Диалог выбора исходного файла или папки и формата нового архива.
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
namespace Zyl.Desktop;

internal static class CreateDialog
{
    internal static async Task<string?> Show(Window parent, FrameworkElement root, string? source)
    {
        var preferences = Preferences.Read();
        var panel = new StackPanel { Spacing = 12, MinWidth = 350 };
        var path = Ui.Label(source ?? Text.Get("Select")); panel.Children.Add(path);
        var actions = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 }; panel.Children.Add(actions);
        var format = new ComboBox { Header = Text.Get("Format"), ItemsSource = new[] { "ZIP", "7z" }, SelectedIndex = preferences.Format, HorizontalAlignment = HorizontalAlignment.Stretch }; panel.Children.Add(format);
        var password = new PasswordBox { Header = Text.Get("OptionalPassword") }; panel.Children.Add(password);
        var dest = Ui.Label(""); panel.Children.Add(dest);
        string? output = null;
        var dialog = new ContentDialog { XamlRoot = root.XamlRoot, RequestedTheme = root.ActualTheme, Title = Text.Get("NewArchive"), Content = panel, PrimaryButtonText = Text.Get("Create"), CloseButtonText = Text.Get("Cancel") };

        void Update()
        {
            dialog.IsPrimaryButtonEnabled = source != null; if (source == null) return; path.Text = source;
            var leaf = Directory.Exists(source) ? Path.GetFileName(Path.TrimEndingDirectorySeparator(source)) : Path.GetFileNameWithoutExtension(source);
            var dir = Path.GetDirectoryName(source); if (dir == null) { dialog.IsPrimaryButtonEnabled = false; return; }
            output = Engine.FreePath(Path.Combine(dir, leaf + (format.SelectedIndex == 0 ? ".zip" : ".7z"))); dest.Text = output;
        }

        async Task Pick(bool folder) { var value = await Ui.Pick(parent, folder); if (value != null) { source = value; Update(); } }
        actions.Children.Add(Ui.Action("PickFile", Symbol.Document, async (_, _) => await Pick(false)));
        actions.Children.Add(Ui.Action("PickFolder", Symbol.Folder, async (_, _) => await Pick(true)));
        format.SelectionChanged += (_, _) => Update(); Update();
        if (await dialog.ShowAsync() != ContentDialogResult.Primary || source == null || output == null) return null;
        var pass = password.Password;
        return await NativeProgress.Run(parent, "create", source, output, pass);
    }
}
