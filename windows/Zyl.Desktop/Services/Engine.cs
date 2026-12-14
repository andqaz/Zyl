// Запускает ядро без консоли, передаёт пароль по stdin и сохраняет бинарный stdout без перекодирования.
using System.Diagnostics;
using System.Text;
using System.Text.Json;
namespace Zyl.Desktop;

internal sealed record Member(string Name, ulong Size, bool Directory, bool Encrypted);
internal static class Engine
{
    internal static string Core => Path.Combine(AppContext.BaseDirectory, "zyl.exe");

    internal static string Native(string archive)
    {
        // Ищем исполняемый модуль относительно каталога установки.
        var full = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "7-Zip", "7z.exe");
        return File.Exists(full) ? full : Path.Combine(AppContext.BaseDirectory, "zyl-7zr.exe");
    }

    internal static async Task<string> Run(string exe, IEnumerable<string> args, string? password = null, Stream? output = null, Action<string>? progress = null, string? cwd = null, CancellationToken cancellation = default)
    {
        // Объект описывает будущий процесс. Управление завершением начинается после его запуска.
        var info = new ProcessStartInfo(exe) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true, RedirectStandardInput = true, StandardErrorEncoding = Encoding.UTF8, StandardOutputEncoding = Encoding.UTF8, StandardInputEncoding = new UTF8Encoding(false), WorkingDirectory = cwd ?? AppContext.BaseDirectory };
        foreach (var arg in args) info.ArgumentList.Add(arg);
        // Дочерние процессы входят в одно отменяемое задание.
        using var job = cancellation.CanBeCanceled ? new ProcessJob() : null;
        if (job != null) info.Environment["ZYL_WAIT_FOR_OWNER"] = "1";
        cancellation.ThrowIfCancellationRequested();
        // Дескриптор запущенной команды сохраняется до чтения результата.
        using var process = Process.Start(info) ?? throw new IOException(exe);
        // Отмена закрывает задание со всем деревом процессов.
        using var cancelRegistration = cancellation.Register(() => job?.Dispose());
        // Диагностика читается одновременно с stdout, чтобы не переполнить канал.
        var errors = process.StandardError.ReadToEndAsync();

        async Task<string> Read()
        {
            if (output != null) { await process.StandardOutput.BaseStream.CopyToAsync(output); return ""; }
            if (progress == null) return await process.StandardOutput.ReadToEndAsync();
            while (await process.StandardOutput.ReadLineAsync() is { } line) progress(line);
            return "";
        }
        // Чтение stdout запускается до ожидания завершения.
        var reading = Read();
        try
        {
            if (job != null) { cancellation.ThrowIfCancellationRequested(); job.Attach(process); await process.StandardInput.BaseStream.WriteAsync(new byte[] { 1 }, cancellation); }
            if (password != null) await process.StandardInput.WriteLineAsync(password);
            process.StandardInput.Close();
            // Вывод и диагностика остаются раздельными до проверки кода выхода.
            var result = await reading; await process.WaitForExitAsync(); var detail = await errors;
            cancellation.ThrowIfCancellationRequested();
            if (process.ExitCode != 0) throw new IOException(string.IsNullOrWhiteSpace(detail) ? $"Zyl ({process.ExitCode})" : detail.Trim());
            return result;
        }
        catch { if (!process.HasExited) process.Kill(true); await process.WaitForExitAsync(); cancellation.ThrowIfCancellationRequested(); throw; }
    }

    internal static async Task<Member[]> Catalog(string path, string? pass) =>
        JsonSerializer.Deserialize<Member[]>(await Run(Core, ["catalog", path], pass)) ?? [];

    internal static string FreePath(string proposed)
    {
        // Новый файл должен остаться в выбранной папке, номер вставляется до расширения.
        var dir = Path.GetDirectoryName(proposed)!; var stem = Path.GetFileNameWithoutExtension(proposed); var ext = Path.GetExtension(proposed);
        // Первая попытка использует исходное имя, остальные — свободный суффикс.
        for (int i = 1; ; i++) { var path = i == 1 ? proposed : Path.Combine(dir, $"{stem} ({i}){ext}"); if (!Path.Exists(path)) return path; }
    }
}
