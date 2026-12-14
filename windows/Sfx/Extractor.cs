// Извлекает записи с сохранением времени, проверкой целостности и атомарной
// заменой файлов. Запускать разрешается только записанный в этом сеансе файл.
using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using System.Linq;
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
                var items = new List<(ZipEntry Entry, string Name, string Target)>();
                long largest = 0;
                foreach (ZipEntry entry in archive)
                {
                    token.ThrowIfCancellationRequested();
                    var name = Paths.Validate(entry.IsDirectory ? entry.Name.TrimEnd('/') : entry.Name);
                    if (!seen.Add(name)) throw new InvalidDataException(Texts.Duplicate + " " + name);
                    var target = Path.Combine(dest, name.Replace('/', Path.DirectorySeparatorChar));
                    if (!entry.IsDirectory && (!entry.IsFile || string.Equals(target, exe, StringComparison.OrdinalIgnoreCase)))
                        throw new InvalidDataException(Texts.Invalid);
                    items.Add((entry, name, target));
                    largest = Math.Max(largest, entry.Size);
                    meter.Count(entry.Size);
                }
                archive.Password = password;
                bool keepPromptOrder = options.Collision == Collision.Ask && Directory.EnumerateFileSystemEntries(dest).Any();
                if (items.Count < 128 || keepPromptOrder)
                {
                    foreach (var item in items) ExtractOne(item.Entry, item.Name, item.Target);
                }
                else
                {
                    int workers = Math.Min(Environment.ProcessorCount, items.Count >= 4096 && largest <= (8 << 20) ? 16 : 8);
                    Parallel.ForEach(Batches(items), new ParallelOptions { MaxDegreeOfParallelism = workers, CancellationToken = token }, batch =>
                    {
                        for (int i = batch.Start; i < batch.End; i++)
                        {
                            var item = items[i];
                            ExtractOne(item.Entry, item.Name, item.Target);
                        }
                    });
                }

                void ExtractOne(ZipEntry entry, string name, string target)
                {
                    token.ThrowIfCancellationRequested();
                    if (entry.IsDirectory) { Paths.EnsureDirectory(target); meter.Advance(name, 1); return; }
                    if (!WriteFile(entry, name, target, options.Collision, replace, meter, token, OpenEntry)) return;
                    if (string.Equals(name, options.Launch, StringComparison.OrdinalIgnoreCase)) launch = target;
                }
                Stream OpenEntry(ZipEntry entry)
                {
                    // Потоки данных SharpZipLib синхронизируют позицию общего Segment;
                    // открытие потока также сериализуем для состояния пароля ZipFile.
                    lock (archive) return archive.GetInputStream(entry);
                }
            }
            return launch;
        }
        // Один работник распаковывает соседние записи каталога в пределах
        // бюджета размера. Крупные записи получают отдельную задачу.
        static IEnumerable<(int Start, int End)> Batches(List<(ZipEntry Entry, string Name, string Target)> items)
        {
            const int maxFiles = 128;
            const int maxBytes = 8 << 20;
            for (int start = 0; start < items.Count;)
            {
                int end = start + 1;
                long bytes = items[start].Entry.Size;
                string parent = Path.GetDirectoryName(items[start].Target);
                while (end < items.Count && end - start < maxFiles && bytes <= maxBytes &&
                       items[end].Entry.Size <= maxBytes - bytes && Path.GetDirectoryName(items[end].Target) == parent)
                {
                    bytes += items[end++].Entry.Size;
                }
                yield return (start, end);
                start = end;
            }
        }

        static bool WriteFile(ZipEntry entry, string name, string target, Collision collision,
                Func<string, bool> replace, TransferProgress meter, CancellationToken token, Func<ZipEntry, Stream> open)
        {
            Paths.EnsureDirectory(Path.GetDirectoryName(target));
            Paths.NoLink(target);
            if (File.Exists(target) && (collision == Collision.Newer && File.GetLastWriteTime(target) >= entry.DateTime ||
                    collision == Collision.Ask && !replace(target)))
            {
                meter.Advance(name, Math.Max(1, entry.Size));
                return false;
            }
            string temp = Path.Combine(Path.GetDirectoryName(target), Guid.NewGuid().ToString("N") + ".tmp");
            bool published = false;
            try
            {
                using (var output = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                using (var input = open(entry))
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
                token.ThrowIfCancellationRequested();
                if (File.Exists(target)) File.Replace(temp, target, null); else File.Move(temp, target);
                published = true;
            }
            finally { if (!published) File.Delete(temp); }
            if (entry.Size == 0) meter.Advance(name, 1);
            return true;
        }
    }
}
