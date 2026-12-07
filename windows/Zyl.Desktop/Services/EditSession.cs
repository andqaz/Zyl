// Изолирует рабочую копию выбранной записи и атомарно публикует проверенную версию архива.
using System.Security.Cryptography;
namespace Zyl.Desktop;

internal sealed class EditSession
{
    // Путь оригинала отделён от каталога рабочей копии.
    private readonly string archive, workspace;
    internal Member Member { get; }
    internal string FilePath { get; }
    // Размер и время изменения фиксируются до работы внешнего редактора.
    private (long Length, DateTime Time) baseline;
    // Хеш исходного документа позволяет пропустить сохранение без изменений.
    private byte[] original = [];

    // Доступ к файловой версии ограничен временем проверки или извлечения.
    private (long, DateTime) Stamp() { var f = new FileInfo(archive); return (f.Length, f.LastWriteTimeUtc); }

    private EditSession(string archive, Member entry)
    {
        this.archive = archive; Member = entry; baseline = Stamp();
        // Компоненты внутреннего имени проверяются до создания рабочего пути.
        var parts = entry.Name.Replace('\\', '/').Split('/');
        if (parts.Any(p => p.Length == 0 || p is "." or ".." || p.TrimEnd(' ', '.') != p || p.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
            System.Text.RegularExpressions.Regex.IsMatch(p, @"^(CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])(\.|$)", System.Text.RegularExpressions.RegexOptions.IgnoreCase)))
            throw new IOException(Text.Get("Invalid"));
        workspace = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Zyl", "Working", Guid.NewGuid().ToString("N"));
        FilePath = Path.Combine(workspace, Path.Combine(parts));
    }

    internal static async Task<EditSession> Open(string archive, Member entry, string? pass)
    {
        // У сеанса одна запись и одна область временных файлов.
        var session = new EditSession(archive, entry);
        Directory.CreateDirectory(Path.GetDirectoryName(session.FilePath)!);
        try
        {
            // Доступ к файловой версии ограничен временем проверки или извлечения.
            using (var f = new FileStream(session.FilePath, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                await Engine.Run(Engine.Core, ["read", archive, entry.Name], pass, f);
                if ((ulong)f.Length != entry.Size) throw new InvalidDataException(entry.Name);
            }
            // Доступ к файловой версии ограничен временем проверки или извлечения.
            using (var f = File.OpenRead(session.FilePath)) session.original = await SHA256.HashDataAsync(f);
            // Метка происхождения архива наследуется извлечённым документом.
            var zone = archive + ":Zone.Identifier";
            if (File.Exists(zone)) File.WriteAllText(session.FilePath + ":Zone.Identifier", File.ReadAllText(zone));
            return session;
        }
        catch { Directory.Delete(session.workspace, true); throw; }
    }

    internal async Task<bool> Save(string? pass)
    {
        if (Stamp() != baseline) throw new IOException(Text.Get("Changed", FilePath));
        // Кандидат размещается на томе исходного архива.
        var parent = Path.GetDirectoryName(archive)!;
        // Рабочее дерево воспроизводит пути записей для кодировщика.
        var staging = Directory.CreateTempSubdirectory("ZylEdit-").FullName;
        // Замена оригинала откладывается до проверки новой версии.
        var candidate = Path.Combine(parent, ".zyl-edit-" + Guid.NewGuid().ToString("N") + Path.GetExtension(archive));
        try
        {
            // Имя документа под рабочим корнем соответствует его месту в архиве.
            var relative = Path.GetRelativePath(workspace, FilePath);
            // Фиксированная копия не меняется во время кодирования.
            var copy = Path.Combine(staging, relative); Directory.CreateDirectory(Path.GetDirectoryName(copy)!);
            File.Copy(FilePath, copy);
            // Хеш связывает результат с конкретной редакцией документа. Доступ к файловой версии ограничен временем проверки или извлечения.
            byte[] hash; using (var f = File.OpenRead(copy)) hash = await SHA256.HashDataAsync(f);
            if (hash.SequenceEqual(original)) return false;
            if (Path.GetExtension(archive).Equals(".zip", StringComparison.OrdinalIgnoreCase) && !Member.Encrypted)
                await Engine.Run(Engine.Core, ["replace", archive, Member.Name, copy, candidate]);
            else
            {
                // Внешний кодировщик нужен для защищённых записей и 7z.
                var native = Engine.Native(archive);
                // Аргументы обновления зависят от атрибутов записи.
                var attrs = await Engine.Run(native, ["l", "-slt", "-ba", "-spd", "-sccUTF-8", "--", archive, Member.Name], pass);
                // У новой версии должен сохраниться режим защиты.
                bool encrypted = Member.Encrypted || attrs.Split('\n').Any(s => s.Trim() == "Encrypted = +");
                if (encrypted && pass == null) throw new IOException(Text.Get("Pass"));
                // Ключи передаются напрямую процессу без командной оболочки.
                var args = new List<string> { "u", "-spd", "-mx=1", "-u-", "-up1q1r0x2y2z2w2!" + candidate };
                if (pass != null)
                {
                    args.Add("-p");
                    args.Add(Path.GetExtension(archive).Equals(".7z", StringComparison.OrdinalIgnoreCase) ? "-mhe=on" : "-mem=AES256");
                }
                args.AddRange(["--", archive, relative]);
                // При зашифрованном заголовке 7-Zip отдельно читает пароль исходного и выходного архивов.
                await Engine.Run(native, args, pass == null ? null : string.Join("\n", pass, pass, pass), cwd: staging);
            }
            // Проверяется только заменённая запись, в том числе для solid-блока.
            using (var digest = SHA256.Create())
            // Проверочное чтение сравнивается с сохранённой версией.
            using (var sink = new CryptoStream(Stream.Null, digest, CryptoStreamMode.Write))
            {
                await Engine.Run(Engine.Core, ["read", candidate, Member.Name], pass, sink);
                sink.FlushFinalBlock(); if (!hash.SequenceEqual(digest.Hash!)) throw new InvalidDataException(Member.Name);
            }
            // Эксклюзивная блокировка сериализует сохранения.
            using (var gate = new Mutex(false, "Local\\ZylSave-" + Convert.ToHexString(SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(archive.ToUpperInvariant())))))
            {
                // Замену архива выполняет только владелец именованного мьютекса. После AbandonedMutexException владение переходит текущему потоку.
                bool owned;
                try { owned = gate.WaitOne(0); } catch (AbandonedMutexException) { owned = true; }
                if (!owned) throw new IOException(Text.Get("Changed", FilePath));
                try { if (Stamp() != baseline) throw new IOException(Text.Get("Changed", FilePath)); File.Replace(candidate, archive, null); baseline = Stamp(); original = hash; } finally { gate.ReleaseMutex(); }
            }
            return true;
        }
        finally { if (File.Exists(candidate)) File.Delete(candidate); Directory.Delete(staging, true); }
    }
}
