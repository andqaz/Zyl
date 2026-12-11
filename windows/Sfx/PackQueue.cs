// Подготавливает небольшие ZIP-записи параллельно и записывает их в порядке
// перечисления. Окно ограничено по числу имён и размеру входа; крупные файлы
// передаются потоково. AES и заголовки ZIP остаются ответственностью SharpZipLib.
using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using ICSharpCode.SharpZipLib.Checksum;
using ICSharpCode.SharpZipLib.Zip;
using ICSharpCode.SharpZipLib.Zip.Compression;

namespace Zyl.Sfx
{
    internal static class PackQueue
    {
        const int StreamThreshold = 8 << 20;
        const int WindowBytes = 32 << 20;
        sealed class Prepared
        {
            internal byte[] Data;
            internal long Crc;
            internal bool Deflated;
        }

        internal static void Write(ZipOutputStream zip, List<(string Source, ZipEntry Entry)> entries,
                                   bool encrypt, TransferProgress meter, CancellationToken token)
        {
            int workers = Math.Min(8, Environment.ProcessorCount);
            var parallel = new ParallelOptions { MaxDegreeOfParallelism = workers, CancellationToken = token };
            int start = 0;
            while (start < entries.Count)
            {
                token.ThrowIfCancellationRequested();
                var first = entries[start];
                if (first.Entry.Size > StreamThreshold)
                {
                    Builder.Add(zip, first.Source, first.Entry, encrypt, meter, token);
                    start++;
                    continue;
                }
                int end = start;
                long bytes = 0;
                while (end < entries.Count && end - start < 64 * workers)
                {
                    long size = entries[end].Entry.Size;
                    if (size > StreamThreshold || bytes + size > WindowBytes) break;
                    bytes += size;
                    end++;
                }
                var prepared = new Prepared[end - start];
                Parallel.For(start, end, parallel, () => (Deflater)null, (index, state, encoder) =>
                {
                    var item = entries[index];
                    if (!item.Entry.IsDirectory && item.Entry.Size > 0)
                        prepared[index - start] = Prepare(item.Source, (int)item.Entry.Size, encrypt, ref encoder);
                    return encoder;
                }, encoder => { });
                for (int i = start; i < end; i++)
                {
                    token.ThrowIfCancellationRequested();
                    var item = entries[i];
                    var part = prepared[i - start];
                    if (part == null)
                    {
                        Builder.Add(zip, item.Source, item.Entry, encrypt, meter, token);
                        continue;
                    }
                    var entry = item.Entry;
                    if (part.Deflated)
                    {
                        entry.Crc = part.Crc;
                        entry.CompressedSize = part.Data.Length;
                        entry.CompressionMethod = CompressionMethod.Deflated;
                        zip.PutNextPassthroughEntry(entry);
                    }
                    else
                    {
                        if (encrypt) entry.AESKeySize = 256;
                        else entry.CompressionMethod = CompressionMethod.Stored;
                        zip.PutNextEntry(entry);
                    }
                    zip.Write(part.Data, 0, part.Data.Length);
                    zip.CloseEntry();
                    meter.Advance(entry.Name, entry.Size);
                }
                start = end;
            }
        }

        static Prepared Prepare(string source, int size, bool encrypt, ref Deflater encoder)
        {
            Builder.CheckSource(source);
            var data = new byte[size];
            using (var input = File.OpenRead(source))
            {
                int used = 0;
                while (used < size)
                {
                    int n = input.Read(data, used, size - used);
                    if (n == 0) throw new EndOfStreamException(source);
                    used += n;
                }
                if (input.ReadByte() != -1) throw new IOException(Texts.Invalid + " " + source);
            }
            if (encrypt || size < 4) return new Prepared { Data = data };
            if (encoder == null) encoder = new Deflater(5, true);
            else encoder.Reset();
            encoder.SetInput(data);
            encoder.Finish();
            // Если результат не помещается в размер исходника, выбираем Store.
            var encoded = new byte[size];
            int length = encoder.Deflate(encoded, 0, size);
            if (!encoder.IsFinished || length >= size) return new Prepared { Data = data };
            var crc = new Crc32();
            crc.Update(data);
            Array.Resize(ref encoded, length);
            return new Prepared { Data = encoded, Deflated = true, Crc = crc.Value };
        }
    }
}
