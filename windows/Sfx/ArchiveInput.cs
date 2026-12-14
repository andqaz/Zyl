// Готовит содержимое открытого архива для мастера SFX через штатный декодер Zyl.
// Временное дерево принадлежит одному окну и удаляется после его закрытия.
using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text;
using System.Threading;

namespace Zyl.Sfx
{
    internal sealed class ArchiveInput : IDisposable
    {
        readonly string scratch = Path.Combine(Path.GetTempPath(), "Zyl-SFX-" + Guid.NewGuid().ToString("N"));
        internal readonly string Source, Password;
        readonly uint codePage;

        internal ArchiveInput(string source, string password, uint codePage)
        {
            Source = source;
            Password = password;
            this.codePage = codePage;
        }

        internal string[] Read(CancellationToken token)
        {
            Paths.EnsureDirectory(scratch);
            var content = Path.Combine(scratch, "archive");
            var cli = Path.Combine(Path.GetDirectoryName(Builder.Self), "zyl.exe");
            var info = new ProcessStartInfo(cli)
            {
                Arguments = "extract " + (Password.Length == 0 ? "" : "-native ") +
                    "-cp " + codePage.ToString(CultureInfo.InvariantCulture) + " \"" + Source + "\" \"" + content + "\"",
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardInput = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                StandardErrorEncoding = Encoding.UTF8
            };
            using (var proc = Process.Start(info))
            {
                var errors = proc.StandardError.ReadToEndAsync();
                var output = proc.StandardOutput.BaseStream.CopyToAsync(Stream.Null);
                using (var input = proc.StandardInput.BaseStream)
                {
                    byte[] secret = Encoding.UTF8.GetBytes(Password + "\n");
                    try { input.Write(secret, 0, secret.Length); }
                    finally { Array.Clear(secret, 0, secret.Length); }
                }
                // Декодер сам завершает дочерние процессы и закрывает рабочие файлы.
                proc.WaitForExit();
                output.GetAwaiter().GetResult();
                var message = errors.GetAwaiter().GetResult().Trim();
                token.ThrowIfCancellationRequested();
                if (proc.ExitCode != 0) throw new IOException(message.Length == 0 ? Texts.Invalid : message);
            }
            return Directory.GetFileSystemEntries(content);
        }

        public void Dispose()
        {
            if (Directory.Exists(scratch)) Paths.RemovePrivateTree(scratch);
        }
    }
}
