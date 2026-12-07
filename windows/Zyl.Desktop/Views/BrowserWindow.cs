// Главное окно WinUI: навигация по архиву, выбор языка, открытие рабочих копий и команды сохранения.
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.Storage;
using Windows.System;
namespace Zyl.Desktop;

internal sealed partial class BrowserWindow : Window
{
    private readonly Grid root = new() { Padding = new Thickness(22, 12, 22, 16), RowSpacing = 12 };
    private readonly ListView list = new() { SelectionMode = ListViewSelectionMode.Single };
    private readonly TextBox search = new() { Width = 210 };
    private readonly TextBlock status = Ui.Label("");
    private readonly TextBlock heading = Ui.Label("", 26);
    private readonly TextBlock breadcrumb = Ui.Label("");
    private readonly ProgressBar busy = new() { Height = 3, Visibility = Visibility.Collapsed };
    private readonly Image artwork = new() { Width = 66, Height = 66 };
    private readonly Dictionary<string, EditSession> sessions = new();
    private Member[] members = [];
    private string? archive, password;
    private string folder = "";
    private bool running;
    private AppBarButton openFile = null!, save = null!, up = null!;
    private AppBarButton extract = null!;

    internal BrowserWindow(string mode, string? path)
    {
        Ui.Frame(this, 1020, 720); Build(); BuildNavigation();
        root.Loaded += async (_, _) => { var initial = path; path = null; if (initial != null) await Guard(async () => { if (mode == "create") { await Create(initial); } else { await Load(initial); } }); };
    }

    private async Task Guard(Func<Task> action)
    {
        if (running) return; running = true; root.IsHitTestVisible = false; busy.Visibility = Visibility.Visible; busy.IsIndeterminate = true;
        try { await action(); }
        catch (Exception ex) { await Ui.Message(root, "Error", ex.Message); }
        finally { running = false; root.IsHitTestVisible = true; busy.Visibility = Visibility.Collapsed; busy.IsIndeterminate = false; RefreshButtons(); }
    }

    private async Task Load(string path)
    {
        path = Path.GetFullPath(path); string? pass = null; Member[] items;
        try { items = await Engine.Catalog(path, null); }
        catch (IOException) when (Path.GetExtension(path).Equals(".7z", StringComparison.OrdinalIgnoreCase))
        {
            pass = await Ui.Password(root); if (pass == null) return; items = await Engine.Catalog(path, pass);
        }
        archive = path; Title = Path.GetFileName(path) + " — Zyl"; members = items; password = pass; folder = ""; search.Text = ""; status.Text = ""; Render();
    }

    private async Task Create(string? source) { var result = await CreateDialog.Show(this, root, source); if (result != null) await Load(result); }

    private async Task OpenArchive() { var path = await Ui.Pick(this, false, true); if (path != null) await Load(path); }

    private async Task OpenSelected()
    {
        if (list.SelectedItem is not Row row) return;
        if (row.Folder) { folder = row.Path + "/"; search.Text = ""; Render(); return; }
        if (archive == null || row.Entry == null) return;
        var key = archive + "\0" + row.Entry.Name;
        if (!sessions.TryGetValue(key, out var edit))
        {
            if (members.Count(m => m.Name == row.Entry.Name) != 1) throw new IOException(Text.Get("Invalid"));
            if (row.Entry.Encrypted && password == null) { password = await Ui.Password(root); if (password == null) return; }
            try { edit = await EditSession.Open(archive, row.Entry, password); }
            catch (IOException ex) when (password == null && ArchiveAccess.PasswordError(ex))
            {
                password = await Ui.Password(root); if (password == null) return; edit = await EditSession.Open(archive, row.Entry, password);
            }
            sessions[key] = edit;
        }
        var file = await StorageFile.GetFileFromPathAsync(edit.FilePath);
        var launched = await Launcher.LaunchFileAsync(file, new LauncherOptions { TreatAsUntrusted = true });
        status.Text = launched ? Text.Get("Editing", edit.FilePath) : Text.Get("FailedLaunch", edit.FilePath);
    }

    private async Task SaveSelected()
    {
        if (archive == null || list.SelectedItem is not Row row || row.Entry == null || !sessions.TryGetValue(archive + "\0" + row.Entry.Name, out var edit)) return;
        var d = new ContentDialog { XamlRoot = root.XamlRoot, RequestedTheme = root.ActualTheme, Title = Text.Get("Confirm"), Content = row.Entry.Name, PrimaryButtonText = Text.Get("Save"), CloseButtonText = Text.Get("Cancel") };
        if (await d.ShowAsync() != ContentDialogResult.Primary) return;
        bool changed;
        try { changed = await edit.Save(password); }
        catch (IOException ex) when (password == null && ArchiveAccess.PasswordError(ex)) { password = await Ui.Password(root); if (password == null) return; changed = await edit.Save(password); }
        if (changed) { members = await Engine.Catalog(archive, password); Render(); }
        status.Text = Text.Get(changed ? "Saved" : "NoChange");
    }

    private void RefreshButtons()
    {
        bool file = list.SelectedItem is Row { Folder: false };
        openFile.IsEnabled = list.SelectedItem != null; save.IsEnabled = file && list.SelectedItem is Row row && sessions.ContainsKey(archive + "\0" + row.Entry?.Name);
        up.IsEnabled = folder != ""; extract.IsEnabled = archive != null;
    }
}
