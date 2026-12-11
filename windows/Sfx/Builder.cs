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
            foreach (var root in roots)
                Collect(entries, root, Path.GetFileName(root), token);
            var meter = new TransferProgress(progress);
            foreach (var item in entries) meter.Count(item.Entry.Size);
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
                        foreach (var item in entries)
                            Add(zip, item.Source, item.Entry, password.Length != 0, meter, token);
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

        static void Collect(List<(string Source, ZipEntry Entry)> entries, string source, string name, CancellationToken token)
        {
            token.ThrowIfCancellationRequested();
            Paths.NoLink(source);
            name = Paths.Validate(name);
            bool directory = Directory.Exists(source);
            entries.Add((source, new ZipEntry(name + (directory ? "/" : ""))
            {
                DateTime = File.GetLastWriteTime(source),
                IsUnicodeText = true,
                Size = directory ? 0 : new FileInfo(source).Length
            }));
            if (directory)
                foreach (var child in Directory.EnumerateFileSystemEntries(source))
                    Collect(entries, child, name + "/" + Path.GetFileName(child), token);
        }

        static void Add(ZipOutputStream zip, string source, ZipEntry entry, bool encrypt, TransferProgress meter, CancellationToken token)
        {
            token.ThrowIfCancellationRequested();
            if (encrypt && !entry.IsDirectory) entry.AESKeySize = 256;
            zip.PutNextEntry(entry);
            if (!entry.IsDirectory)
            {
                Paths.NoLink(source);
                for (var parent = Directory.GetParent(source); parent != null; parent = parent.Parent)
                    Paths.NoLink(parent.FullName);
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
