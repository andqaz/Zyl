// Извлекает записи с сохранением времени, проверкой целостности и атомарной
// заменой файлов. Запускать разрешается только записанный в этом сеансе файл.
using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using ICSharpCode.SharpZipLib.Zip;
using ICSharpCode.SharpZipLib.Checksum;

namespace Zyl.Sfx
{
    internal static class Extractor
    {
        internal static string Extract(string exe, Package options, string dest, string password,
                Func<string, bool> replace, Action<string, int> progress, CancellationToken token)
        {
            string launch = null;
            Paths.EnsureDirectory(dest);
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            using (var file = File.OpenRead(exe))
            using (var archive = new ZipFile(new Segment(file, options.Offset, options.Length)))
            {
                var meter = new TransferProgress(progress);
                foreach (ZipEntry entry in archive)
                {
                    token.ThrowIfCancellationRequested();
                    meter.Count(entry.Size);
                }
                archive.Password = password;
                foreach (ZipEntry entry in archive)
                {
                    token.ThrowIfCancellationRequested();
                    var name = Paths.Validate(entry.IsDirectory ? entry.Name.TrimEnd('/') : entry.Name);
                    if (!seen.Add(name)) throw new InvalidDataException(Texts.Duplicate + " " + name);
                    var target = Path.Combine(dest, name.Replace('/', '\\'));
                    if (entry.IsDirectory) { Paths.EnsureDirectory(target); meter.Advance(name, 1); continue; }
                    if (!entry.IsFile || string.Equals(target, exe, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException(Texts.Invalid);
                    Paths.EnsureDirectory(Path.GetDirectoryName(target));
                    Paths.NoLink(target);
                    if (File.Exists(target) && (options.Collision == Collision.Newer && File.GetLastWriteTime(target) >= entry.DateTime ||
                            options.Collision == Collision.Ask && !replace(target)))
                    {
                        meter.Advance(name, Math.Max(1, entry.Size));
                        continue;
                    }
                    string temp = Path.Combine(Path.GetDirectoryName(target), Guid.NewGuid().ToString("N") + ".tmp");
                    try
                    {
                        using (var output = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                        using (var input = archive.GetInputStream(entry))
                        {
                            var crc = new Crc32();
                            Builder.Copy(input, output, token, (buf, n) =>
                            {
                                crc.Update(new ArraySegment<byte>(buf, 0, n));
                                meter.Advance(name, n);
                            });
                            if (output.Length != entry.Size || (entry.AESKeySize == 0 && crc.Value != entry.Crc))
                                throw new InvalidDataException(Texts.Invalid);
                        }
                        File.SetLastWriteTime(temp, entry.DateTime);
                        Paths.NoLink(target);
                        if (File.Exists(target)) File.Replace(temp, target, null); else File.Move(temp, target);
                    }
                    finally { File.Delete(temp); }
                    if (entry.Size == 0) meter.Advance(name, 1);
                    if (string.Equals(name, options.Launch, StringComparison.OrdinalIgnoreCase)) launch = target;
                }
            }
            return launch;
        }
    }
}
