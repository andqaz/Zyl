// Общая обработка запросов пароля от ядра и библиотек ZIP и 7z.
namespace Zyl.Desktop;

internal static class ArchiveAccess
{
    internal static bool PasswordError(Exception ex)
    {
        var s = ex.Message.ToLowerInvariant();
        return new[] { "password", "break signaled", "encrypt", "парол", "шифр", "checksum", "data error", "decod", "заголов", "құпиясөз" }.Any(s.Contains);
    }
}
