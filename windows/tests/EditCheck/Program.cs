// Проверяет выборочное чтение, сохранение и неизменность соседней записи для ZIP и 7z.
using Zyl.Desktop;

// Все файлы сценария создаются в изолированном каталоге.
var root = Directory.CreateTempSubdirectory("ZylEditCheck-").FullName;
try
{
    // Исходные файлы остаются доступны для сравнения.
    var source = Directory.CreateDirectory(Path.Combine(root, "source")).FullName;
    // Вложенная папка проверяет сохранение пути записи.
    var nested = Directory.CreateDirectory(Path.Combine(source, "folder")).FullName;
    await File.WriteAllTextAsync(Path.Combine(nested, "Қазақ.txt"), "до");
    await File.WriteAllTextAsync(Path.Combine(source, "другой.txt"), "untouched");
    foreach (var ext in new[] { ".zip", ".7z" })
        foreach (var password in new string?[] { null, "test-P4ss" })
        {
            // Выходной архив используется для чтения и изменения.
            var archive = Path.Combine(root, (password == null ? "plain" : "encrypted") + ext);
            // Аргументы упаковки зависят от выбранного тестового формата.
            List<string> argsPack = ["pack"];
            if (password != null) argsPack.Add("-password");
            argsPack.AddRange([source, archive]);
            await Engine.Run(Engine.Core, argsPack, password);
            // Содержимое каталога проверяется после открытия архива.
            var members = await Engine.Catalog(archive, password);
            // Для редактирования используется конкретная запись из каталога.
            var entry = members.Single(m => m.Name.Replace('\\', '/') == "folder/Қазақ.txt");
            // Изменённая рабочая копия должна вернуться в ту же запись.
            var edit = await EditSession.Open(archive, entry, password);
            if (await File.ReadAllTextAsync(edit.FilePath) != "до") throw new InvalidDataException(entry.Name);
            await File.WriteAllTextAsync(edit.FilePath, "после өңдеу");
            if (!await edit.Save(password) || await edit.Save(password)) throw new InvalidDataException("save");
            if (await Engine.Run(Engine.Core, ["read", archive, entry.Name], password) != "после өңдеу" ||
                await Engine.Run(Engine.Core, ["read", archive, "другой.txt"], password) != "untouched")
                throw new InvalidDataException(archive);
            File.Delete(edit.FilePath);
            Console.WriteLine($"OK {Path.GetFileName(archive)}");
        }
}
finally { Directory.Delete(root, true); }
