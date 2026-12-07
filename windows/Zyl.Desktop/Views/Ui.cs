// Общие нативные элементы диалогов, выбора путей и оформления окон.
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.Storage.Pickers;
using WinRT.Interop;
namespace Zyl.Desktop;

internal static class Ui
{
    internal static TextBlock Label(string text, double size = 14) => new() { Text = text, FontSize = size, TextWrapping = TextWrapping.Wrap };

    internal static Button Action(string key, Symbol icon, RoutedEventHandler handler)
    {
        var content = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        content.Children.Add(new SymbolIcon(icon) { IsTabStop = false }); content.Children.Add(Label(Text.Get(key)));
        var b = new Button { Content = content };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(b, Text.Get(key)); b.Click += handler; return b;
    }

    internal static async Task Message(FrameworkElement root, string title, string detail)
    {
        await new ContentDialog { XamlRoot = root.XamlRoot, Title = Text.Get(title), Content = new TextBox { Text = detail, IsReadOnly = true, TextWrapping = TextWrapping.Wrap, MaxHeight = 260 }, CloseButtonText = Text.Get("Close") }.ShowAsync();
    }

    internal static async Task<string?> Password(FrameworkElement root)
    {
        var box = new PasswordBox { Header = Text.Get("PasswordHint") };
        var d = new ContentDialog { XamlRoot = root.XamlRoot, Title = Text.Get("Pass"), Content = box, PrimaryButtonText = Text.Get("Unlock"), CloseButtonText = Text.Get("Cancel"), DefaultButton = ContentDialogButton.Primary };
        return await d.ShowAsync() == ContentDialogResult.Primary ? box.Password : null;
    }

    internal static async Task<string?> Pick(Window window, bool folder, bool archive = false)
    {
        if (folder) { var p = new FolderPicker(); p.FileTypeFilter.Add("*"); InitializeWithWindow.Initialize(p, WindowNative.GetWindowHandle(window)); return (await p.PickSingleFolderAsync())?.Path; }
        var picker = new FileOpenPicker(); foreach (var ext in archive ? new[] { ".zip", ".7z" } : new[] { "*" }) picker.FileTypeFilter.Add(ext);
        InitializeWithWindow.Initialize(picker, WindowNative.GetWindowHandle(window)); return (await picker.PickSingleFileAsync())?.Path;
    }

    internal static void Frame(Window window, int w, int h)
    {
        window.Title = "Zyl"; window.SystemBackdrop = new MicaBackdrop(); window.AppWindow.Resize(new(w, h));
        window.AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "Zyl.ico"));
    }
}
