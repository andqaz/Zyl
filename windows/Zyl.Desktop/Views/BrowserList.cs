// Строит список текущей папки с учётом поиска и показывает состояние пустого архива.
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media.Imaging;
namespace Zyl.Desktop;

internal sealed partial class BrowserWindow
{
    private void Render()
    {
        // Словарь объединяет неявные папки с одинаковым полным именем.
        var rows = new Dictionary<string, Row>(StringComparer.Ordinal);
        foreach (var entry in members)
        {
            // Нормализованное архивное имя сохраняет исходный регистр.
            var path = entry.Name.Replace('\\', '/').TrimEnd('/');
            if (!path.StartsWith(folder, StringComparison.Ordinal) || path.Length <= folder.Length) continue;
            // После удаления префикса первый разделитель отделяет видимую часть имени.
            var rest = path[folder.Length..]; var slash = rest.IndexOf('/'); var name = slash < 0 ? rest : rest[..slash];
            if (!name.Contains(search.Text ?? "", StringComparison.CurrentCultureIgnoreCase)) continue;
            // Наличие потомков подразумевает папку даже без отдельной записи.
            bool dir = slash >= 0 || entry.Directory;
            rows.TryAdd(folder + name, new Row(folder + name, name, dir, dir ? null : entry, dir ? Text.Get("Folder") : FormatSize(entry.Size), dir ? "\uE8B7" : "\uE8A5"));
        }
        list.ItemsSource = rows.Values.OrderByDescending(r => r.Folder).ThenBy(r => r.Name, StringComparer.CurrentCultureIgnoreCase).ToList();
        heading.Text = archive == null ? Text.Get("Choose") : Path.GetFileName(archive);
        breadcrumb.Text = archive == null ? "ZIP  /  7z" : Text.Get("Root") + (folder == "" ? "" : "  /  " + folder.TrimEnd('/').Replace("/", "  /  ")) + "    ·    " + Text.Get("Items", rows.Count);
        // Ресурс выбирается по типу открытого архива.
        var asset = archive == null ? "Zyl" : Path.GetExtension(archive).Equals(".zip", StringComparison.OrdinalIgnoreCase) ? "Zip" : "SevenZip";
        artwork.Source = new BitmapImage(new Uri(Path.Combine(AppContext.BaseDirectory, "Assets", asset + ".png")));
        // Состояние сеанса определяет видимость двух представлений.
        var loaded = archive != null;
        foreach (var element in archiveControls) element.Visibility = loaded ? Visibility.Visible : Visibility.Collapsed;
        welcome.Visibility = loaded ? Visibility.Collapsed : Visibility.Visible;
        empty.Visibility = loaded && rows.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        empty.Text = Text.Get(string.IsNullOrWhiteSpace(search.Text) ? "EmptyFolder" : "NoMatches");
        RefreshButtons();
    }

    private static string FormatSize(ulong size) => size switch { >= 1UL << 30 => $"{size / (double)(1UL << 30):0.##} GiB", >= 1UL << 20 => $"{size / (double)(1UL << 20):0.##} MiB", >= 1024 => $"{size / 1024d:0.#} KiB", _ => $"{size} B" };
}
