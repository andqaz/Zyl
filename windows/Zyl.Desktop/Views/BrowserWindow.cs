// Главное окно WinUI: навигация по архиву, выбор языка, открытие рабочих копий и команды сохранения.
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.Storage;
using Windows.System;
namespace Zyl.Desktop;

internal sealed partial class BrowserWindow : Window
{
    // Корневой контейнер задаёт тему и владельца диалогов.
    private readonly Grid root = new() { Padding = new Thickness(22, 12, 22, 16), RowSpacing = 12 };
    // Список показывает только текущий уровень архива.
    private readonly ListView list = new() { SelectionMode = ListViewSelectionMode.Single };
    // Фильтр изменяет представление, сохраняя полный каталог.
    private readonly TextBox search = new() { Width = 210 };
    // Итог текущей операции выводится отдельно от содержимого.
    private readonly TextBlock status = Ui.Label("");
    // Заголовок зависит от открытого архива.
    private readonly TextBlock heading = Ui.Label("", 26);
    // Показывает текущий путь внутри архива.
    private readonly TextBlock breadcrumb = Ui.Label("");
    // Индикатор остаётся доступным во время асинхронного запроса.
    private readonly ProgressBar busy = new() { Height = 3, Visibility = Visibility.Collapsed };
    // Изображение зависит от формата архива.
    private readonly Image artwork = new() { Width = 66, Height = 66 };
    // Открытые документы индексируются по имени записи.
    private readonly Dictionary<string, EditSession> sessions = new();
    // Неотфильтрованный каталог нужен для навигации по папкам.
    private Member[] members = [];
    // Путь текущего архива живёт до смены сеанса. Секрет используется при повторном доступе к защищённым записям.
    private string? archive, password;
    // Префикс виртуальной папки задаёт корень текущего вида.
    private string folder = "";
    // Исключает одновременное выполнение несовместимых команд.
    private bool running;
    // Доступность открытия зависит от текущей строки. Возвращает версию документа из сеанса редактирования. Переход на родительский уровень доступен внутри папки.
    private AppBarButton openFile = null!, save = null!, up = null!;
    // Команда извлечения использует открытый архив.
    private AppBarButton extract = null!;

    internal BrowserWindow(string mode, string? path)
    {
        Ui.Frame(this, 1020, 720); Build(); BuildNavigation();
        // При запуске по ассоциации архив известен до появления окна.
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
        // Пароль передаётся ядру с отдельным запросом при необходимости. Элементы становятся видимыми после успешного чтения.
        path = Path.GetFullPath(path); string? pass = null; Member[] items;
        try { items = await Engine.Catalog(path, null); }
        catch (IOException) when (Path.GetExtension(path).Equals(".7z", StringComparison.OrdinalIgnoreCase))
        {
            pass = await Ui.Password(root); if (pass == null) return; items = await Engine.Catalog(path, pass);
        }
        archive = path; Title = Path.GetFileName(path) + " — Zyl"; members = items; password = pass; folder = ""; search.Text = ""; status.Text = ""; Render();
    }

    // Результат операции используется после завершения ожидания.
    private async Task Create(string? source) { var result = await CreateDialog.Show(this, root, source); if (result != null) await Load(result); }

    // Выбранный файловый путь сохраняется для следующей команды.
    private async Task OpenArchive() { var path = await Ui.Pick(this, false, true); if (path != null) await Load(path); }

    private async Task OpenSelected()
    {
        if (list.SelectedItem is not Row row) return;
        if (row.Folder) { folder = row.Path + "/"; search.Text = ""; Render(); return; }
        if (archive == null || row.Entry == null) return;
        // Полное имя отделяет документы с одинаковыми именами в разных папках.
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
        // Рабочая копия используется для запуска внешнего приложения.
        var file = await StorageFile.GetFileFromPathAsync(edit.FilePath);
        // Отказ оболочки при запуске должен быть виден пользователю.
        var launched = await Launcher.LaunchFileAsync(file, new LauncherOptions { TreatAsUntrusted = true });
        status.Text = launched ? Text.Get("Editing", edit.FilePath) : Text.Get("FailedLaunch", edit.FilePath);
    }

    private async Task SaveSelected()
    {
        if (archive == null || list.SelectedItem is not Row row || row.Entry == null || !sessions.TryGetValue(archive + "\0" + row.Entry.Name, out var edit)) return;
        // Модальное подтверждение привязано к XamlRoot окна.
        var d = new ContentDialog { XamlRoot = root.XamlRoot, RequestedTheme = root.ActualTheme, Title = Text.Get("Confirm"), Content = row.Entry.Name, PrimaryButtonText = Text.Get("Save"), CloseButtonText = Text.Get("Cancel") };
        if (await d.ShowAsync() != ContentDialogResult.Primary) return;
        // Результат сохранения определяет необходимость обновления каталога.
        bool changed;
        try { changed = await edit.Save(password); }
        catch (IOException ex) when (password == null && ArchiveAccess.PasswordError(ex)) { password = await Ui.Password(root); if (password == null) return; changed = await edit.Save(password); }
        if (changed) { members = await Engine.Catalog(archive, password); Render(); }
        status.Text = Text.Get(changed ? "Saved" : "NoChange");
    }

    private void RefreshButtons()
    {
        // Рабочая копия используется для запуска внешнего приложения.
        bool file = list.SelectedItem is Row { Folder: false };
        openFile.IsEnabled = list.SelectedItem != null; save.IsEnabled = file && list.SelectedItem is Row row && sessions.ContainsKey(archive + "\0" + row.Entry?.Name);
        up.IsEnabled = folder != ""; extract.IsEnabled = archive != null;
    }
}
