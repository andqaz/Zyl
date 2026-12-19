// Validate independent .NET tasks and synchronous calls on the same snapshot.
using Zyl.Sdk;

var root = Directory.CreateTempSubdirectory("zyl-dotnet-");
try
{
    string FileAt(string name) => Path.Combine(root.FullName, name);
    var archive = new Archive(FileAt("demo.zyl"), args[0]);
    File.WriteAllBytes(FileAt("empty"), []);
    var wide = new Archive(FileAt("solid.zyl"), args[0]);
    await wide.CreateAsync(FileAt("empty"), new CreateOptions(Level: 9) { Solid64 = true, Binary = true });
    wide.Verify();
    if (File.ReadAllBytes(FileAt("solid.zyl"))[5] != 13) throw new InvalidDataException();
    await archive.CreateAsync(FileAt("empty"));
    await Task.WhenAll(archive.VerifyAsync(), archive.VerifyAsync());
    if (archive.List().Single().Path != "empty" || (await archive.ListAsync()).Single().Size != 0)
        throw new InvalidDataException();
    await archive.ConvertToAsync(FileAt("export.zip"));
    archive.ConvertTo(FileAt("export.7z"));
    archive.Extract(FileAt("out"));
    if (!File.Exists(FileAt("out/empty"))) throw new InvalidDataException();
    await archive.EditAsync(FileAt("second.zyl"), [new Change("folder", "photos")]);
    new Archive(FileAt("second.zyl"), args[0]).Verify();
    await archive.ClassicAsync(FileAt("classic.zyl"));
    archive.Protect(FileAt("demo.zyl.rec"));
    try
    {
        await archive.ExtractAsync(FileAt("out"));
        throw new InvalidOperationException("Overwrite accepted");
    }
    catch (ArchiveException e) when (e.Code == "exists") { Console.WriteLine("Conflict rejected"); }
}
finally { root.Delete(true); }
