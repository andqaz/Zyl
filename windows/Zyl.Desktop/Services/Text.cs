// Выбирает язык Windows или сохранённую настройку и загружает словарь интерфейса.
using System.Globalization;
using System.Text.Json;
namespace Zyl.Desktop;

internal static class Text
{
    // Код языка хранится отдельно от общего JSON параметров.
    private static readonly string Settings = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Zyl", "language");
    internal static string Language { get; private set; } = Initial();
    // Словарь соответствует активному языку окна.
    private static Dictionary<string, string> words = Load(Language);

    private static string Initial()
    {
        // Сохранённый выбор имеет приоритет над текущим языком ОС.
        var code = File.Exists(Settings) ? File.ReadAllText(Settings).Trim() : CultureInfo.CurrentUICulture.TwoLetterISOLanguageName;
        return code is "ru" or "kk" ? code : "en";
    }

    private static Dictionary<string, string> Load(string code) => JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "Languages", code + ".json")))!;

    internal static string Get(string key, params object[] args) => string.Format(words[key], args);

    internal static void Set(string code)
    {
        words = Load(code); Language = code; Directory.CreateDirectory(Path.GetDirectoryName(Settings)!); File.WriteAllText(Settings, code);
    }
}
