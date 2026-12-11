// Обходит выбранные источники и пишет ZIP непосредственно за модулем SFX.
// Пароли передаются ZIP-кодеку в памяти; публикация EXE атомарная.
using System;
using System.Collections.Generic;
using System.IO;
using System.Buffers;
using System.Reflection;
using System.Threading;
using ICSharpCode.SharpZipLib.Zip;

namespace Zyl.Sfx
{
    internal static class Builder
    {
        internal static string Self => Assembly.GetExecutingAssembly().Location;

        internal static string MemberName(string[] roots, string file)
        {
            foreach (var root in roots)
            {
                if (string.Equals(file, root, StringComparison.OrdinalIgnoreCase)) return Paths.Validate(Path.GetFileName(root));
                if (file.StartsWith(root + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                    return Paths.Validate(Path.GetFileName(root) + "/" + file.Substring(root.Length + 1));
            }
            throw new IOException(Texts.Outside);
        }

        internal static void Create(string[] roots, string target, Package options, string password,
                                    Action<string, int> progress, CancellationToken token, bool allowReplace = true)
        {
            var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var root in roots)
            {
                if (!names.Add(Paths.Validate(Path.GetFileName(root)))) throw new IOException(Texts.Duplicate);
                if (string.Equals(root, target, StringComparison.OrdinalIgnoreCase) ||
                    target.StartsWith(root + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                    throw new IOException(Texts.Outside);
            }
            var entries = new List<(string Source, ZipEntry Entry)>();
            var meter = new TransferProgress(progress);
            foreach (var root in roots)
            {
                FileSystemInfo source = Directory.Exists(root) ? (FileSystemInfo)new DirectoryInfo(root) : new FileInfo(root);
                Collect(entries, source, Path.GetFileName(root), meter, token);
            }
            bool replaceTarget = allowReplace && File.Exists(target);
            string temp = target + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                using (var output = new FileStream(temp, FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None))
                {
                    using (var stub = File.OpenRead(Self)) stub.CopyTo(output);
                    options.Offset = output.Position;
                    using (var zip = new ZipOutputStream(output))
                    {
                        zip.IsStreamOwner = false;
                        zip.SetLevel(5);
                        if (password.Length != 0) zip.Password = password;
                        PackQueue.Write(zip, entries, password.Length != 0, meter, token);
                        zip.Finish();
                    }
                    options.Password = password.Length != 0;
                    options.WriteFooter(output);
                }
                token.ThrowIfCancellationRequested();
                if (replaceTarget) File.Replace(temp, target, null); else File.Move(temp, target);
            }
            finally { File.Delete(temp); }
        }

        static void Collect(List<(string Source, ZipEntry Entry)> entries, FileSystemInfo source, string name, TransferProgress meter, CancellationToken token)
        {
            token.ThrowIfCancellationRequested();
            // При перечислении каталог уже возвращает атрибуты, время и размер записи.
            var attributes = source.Attributes;
            if ((attributes & FileAttributes.ReparsePoint) != 0) throw new IOException(Texts.Link + " " + source.FullName);
            var directory = source as DirectoryInfo;
            var entry = new ZipEntry(name + (directory != null ? "/" : ""))
            {
                DateTime = source.LastWriteTime,
                IsUnicodeText = true,
                Size = directory != null ? 0 : ((FileInfo)source).Length
            };
            entries.Add((source.FullName, entry));
            meter.Count(entry.Size);
            if (directory != null)
                foreach (var child in directory.EnumerateFileSystemInfos())
                    Collect(entries, child, name + "/" + Paths.Validate(child.Name), meter, token);
        }

        internal static void CheckSource(string source)
        {
            Paths.NoLink(source);
            for (var parent = Directory.GetParent(source); parent != null; parent = parent.Parent)
                Paths.NoLink(parent.FullName);
        }

        internal static void Add(ZipOutputStream zip, string source, ZipEntry entry, bool encrypt, TransferProgress meter, CancellationToken token)
        {
            token.ThrowIfCancellationRequested();
            if (encrypt && !entry.IsDirectory) entry.AESKeySize = 256;
            zip.PutNextEntry(entry);
            if (!entry.IsDirectory)
            {
                CheckSource(source);
                using (var input = File.OpenRead(source))
                    Copy(input, zip, token, (buffer, count) => meter.Advance(entry.Name, count));
            }
            zip.CloseEntry();
            if (entry.Size == 0) meter.Advance(entry.Name, 1);
        }

        internal static void Copy(Stream source, Stream destination, CancellationToken token, Action<byte[], int> inspect = null)
        {
            byte[] buffer = ArrayPool<byte>.Shared.Rent(65536);
            try
            {
                for (int n; (n = source.Read(buffer, 0, buffer.Length)) != 0;)
                {
                    token.ThrowIfCancellationRequested();
                    destination.Write(buffer, 0, n);
                    if (inspect != null) inspect(buffer, n);
                }
            }
            finally { ArrayPool<byte>.Shared.Return(buffer, true); }
        }
    }
}
