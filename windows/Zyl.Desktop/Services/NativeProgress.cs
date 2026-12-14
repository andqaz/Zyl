// Связывает окно просмотра с независимым Win32-процессом. Пароль передаётся по каналу, результат возвращается после публикации.
using System.Diagnostics;
using System.Text;
using Microsoft.UI.Xaml;
namespace Zyl.Desktop;

internal static class NativeProgress
{
    internal static string Executable => Path.Combine(AppContext.BaseDirectory, "Zyl.Progress.exe");

    internal static ProcessStartInfo Command(string mode, string source)
    {
        // Объект описывает будущий процесс. Управление завершением начинается после его запуска.
        var info = new ProcessStartInfo(Executable) { UseShellExecute = false };
        info.ArgumentList.Add(mode); info.ArgumentList.Add(source); return info;
    }

    internal static async Task<string?> Run(Window parent, string mode, string source, string? output = null, string? password = null)
    {
        // Аргументы запуска содержат выбранную операцию и источник.
        var info = Command(mode, source);
        info.RedirectStandardInput = true; info.RedirectStandardOutput = true;
        info.StandardInputEncoding = new UTF8Encoding(false); info.StandardOutputEncoding = Encoding.UTF8;
        if (output != null) info.ArgumentList.Add(output);
        if (!string.IsNullOrEmpty(password)) info.ArgumentList.Add("--password");
        // Дочернее окно работает независимо от просмотрщика.
        using var process = Process.Start(info) ?? throw new IOException(Executable);
        // Обработчик закрытия владельца прекращает попытки закрыть дочернее окно после выхода из Run.
        bool active = true;

        async void OwnerClosed(object sender, WindowEventArgs args)
        {
            // Окно может закрыться до первого показа дочернего диалога.
            while (active && !process.HasExited && !process.CloseMainWindow()) await Task.Delay(20);
        }
        parent.Closed += OwnerClosed;
        try
        {
            if (!string.IsNullOrEmpty(password)) await process.StandardInput.WriteLineAsync(password);
            process.StandardInput.Close();
            // Фактический путь может отличаться от предложенного при конфликте имён.
            var path = await process.StandardOutput.ReadToEndAsync();
            await process.WaitForExitAsync();
            return process.ExitCode == 0 ? path.TrimEnd('\r', '\n') : null;
        }
        finally { active = false; parent.Closed -= OwnerClosed; }
    }
}
