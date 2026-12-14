// Хранит параметры операций и оформления в профиле Windows. Отдельные запуски Проводника читают тот же файл.
using System.Text.Json;
using Microsoft.UI.Xaml;
namespace Zyl.Desktop;

internal sealed record Preferences(int Theme = 0, int Format = 0, int PackThreads = 0, int ExtractThreads = 0, bool SmartRoot = true, int Level = 0)
{
    // Параметры хранятся в профиле текущего пользователя.
    private static readonly string FileName = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Zyl", "preferences.json");

    internal ElementTheme WindowTheme => Theme switch { 1 => ElementTheme.Light, 2 => ElementTheme.Dark, _ => ElementTheme.Default };

    internal static Preferences Read()
    {
        if (!File.Exists(FileName)) return new();
        try
        {
            // Прочитанная конфигурация проверяется до применения.
            var value = JsonSerializer.Deserialize<Preferences>(File.ReadAllText(FileName)) ?? new();
            return value with
            {
                Theme = Math.Clamp(value.Theme, 0, 2),
                Level = Math.Clamp(value.Level, 0, 2),
                Format = Math.Clamp(value.Format, 0, 1),
                PackThreads = Math.Clamp(value.PackThreads, 0, 8),
                ExtractThreads = Math.Clamp(value.ExtractThreads, 0, 8)
            };
        }
        catch (JsonException) { return new(); }
    }

    internal void Save()
    {
        Directory.CreateDirectory(Path.GetDirectoryName(FileName)!);
        // Промежуточная версия записывается до замены настроек.
        var temp = FileName + Guid.NewGuid().ToString("N");
        try { File.WriteAllText(temp, JsonSerializer.Serialize(this)); File.Move(temp, FileName, true); }
        finally { File.Delete(temp); }
    }
}
