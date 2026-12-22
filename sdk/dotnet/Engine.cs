// Transport for the .NET binding. Every call uses a new process and private
// pipes. Read stdout and stderr concurrently to prevent a full-pipe deadlock.
using System.Diagnostics;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Zyl.Sdk;

/// <summary>Archive operation failed. Code is stable across localized OS messages.</summary>
public sealed class ArchiveException : IOException
{
    /// <summary>Machine-readable category returned by the SDK executable.</summary>
    public string Code { get; }

    internal ArchiveException(string message) : base(message)
    {
        Code = message.Split(':', 2)[0];
    }
}

internal sealed class Engine(string archive, string executable, string? password)
{
    private readonly string path = Path.GetFullPath(executable);
    internal static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);

    internal async Task<byte[]> RunAsync(string operation, object arguments)
    {
        var request = JsonSerializer.SerializeToNode(arguments, Json)!.AsObject();
        request["archive"] = archive;
        request["operation"] = operation;
        request["password"] = password;
        byte[] input = JsonSerializer.SerializeToUtf8Bytes(request);
        using var process = Process.Start(new ProcessStartInfo(path)
        {
            CreateNoWindow = true,
            UseShellExecute = false,
            RedirectStandardInput = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            StandardErrorEncoding = Encoding.UTF8,
        }) ?? throw new IOException("Failed to start the ZYL engine.");
        using var output = new MemoryStream();
        var read = process.StandardOutput.BaseStream.CopyToAsync(output);
        var errors = process.StandardError.ReadToEndAsync();
        try
        {
            await process.StandardInput.BaseStream.WriteAsync(input).ConfigureAwait(false);
        }
        finally
        {
            Array.Clear(input);
            process.StandardInput.Close();
        }
        await Task.WhenAll(read, errors, process.WaitForExitAsync()).ConfigureAwait(false);
        if (process.ExitCode != 0)
            throw new ArchiveException(string.IsNullOrWhiteSpace(errors.Result)
                ? "engine: process failed" : errors.Result.Trim());
        return output.ToArray();
    }
}
