// Managed API for the standalone ZYL engine. Sync calls block the caller,
// while Async calls use asynchronous process I/O and never capture UI context.
using System.Text.Json;
namespace Zyl.Sdk;

/// <summary>Level 0 stores bytes. VolumeBytes is zero or at least 1024. Verify checks before publication.</summary>
public sealed record CreateOptions(int Level = 5, bool Dense = false, bool Verify = true,
    long VolumeBytes = 0, bool Recovery = false, bool Resume = false)
{
    /// <summary>Use snapshot 12 Solid compression.</summary>
    [System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingDefault)]
    public bool Solid { get; init; }
    /// <summary>Use the 64 MiB dictionary. Requires a snapshot 13 reader.</summary>
    [System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingDefault)]
    public bool Solid64 { get; init; }
    /// <summary>Try executable filters at level 9 with Solid or Solid64.</summary>
    [System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingDefault)]
    public bool Binary { get; init; }
}

/// <summary>One verified catalog item. Path uses slash separators. Size counts bytes.</summary>
public sealed record Entry(string Path, long Size, bool Directory, DateTimeOffset Modified,
    bool Encrypted, string? Special);

/// <summary>Ordered edit. Use an absolute target path for add, replace or merge.</summary>
public sealed record Change(string Op, string Name, string? Target = null);

/// <summary>A bound archive. Use a trusted engine path. Different tasks need distinct outputs.</summary>
public sealed class Archive
{
    private readonly Engine engine;

    /// <summary>Bind a path without opening the archive. Omit password for unencrypted input.</summary>
    public Archive(string path, string executable, string? password = null)
    {
        engine = new Engine(path, executable, password);
    }

    /// <summary>Create a new archive outside source. Level 0 stores data. Volume sizes are bytes. Throws ArchiveException if the engine rejects the operation.</summary>
    public void Create(string source, CreateOptions? options = null) =>
        CreateAsync(source, options).GetAwaiter().GetResult();

    /// <summary>Create a new archive outside source. Level 0 stores data. Volume sizes are bytes. Await completion before using the output.</summary>
    public Task CreateAsync(string source, CreateOptions? options = null) =>
        engine.RunAsync("create", new { source, options = options ?? new CreateOptions() });

    /// <summary>Verify the full stream and index. Throws on corruption or authentication failure. Throws ArchiveException if the engine rejects the operation.</summary>
    public void Verify() =>
        VerifyAsync().GetAwaiter().GetResult();

    /// <summary>Verify the full stream and index. Throws on corruption or authentication failure. Await completion before using the output.</summary>
    public Task VerifyAsync() =>
        engine.RunAsync("verify", new { });

    /// <summary>Return verified entries in archive order. This materializes the entire catalog. Throws ArchiveException if the engine rejects the operation.</summary>
    public Entry[] List() =>
        ListAsync().GetAwaiter().GetResult();

    /// <summary>Return verified entries in archive order. This materializes the entire catalog. Await completion before using the output.</summary>
    public async Task<Entry[]> ListAsync() =>
        JsonSerializer.Deserialize<Entry[]>(await engine.RunAsync("list", new { }).ConfigureAwait(false), Engine.Json) ?? throw new InvalidDataException();

    /// <summary>Read exactly length bytes from offset, up to 64 MiB. Other frames are not verified. Throws ArchiveException if the engine rejects the operation.</summary>
    public byte[] ReadRange(string member, long offset, long length) =>
        ReadRangeAsync(member, offset, length).GetAwaiter().GetResult();

    /// <summary>Read exactly length bytes from offset, up to 64 MiB. Other frames are not verified. Await completion before using the output.</summary>
    public Task<byte[]> ReadRangeAsync(string member, long offset, long length) =>
        engine.RunAsync("read", new { member, offset, length });

    /// <summary>Extract into a new directory. Empty selection means all. Folder selection includes descendants. Throws ArchiveException if the engine rejects the operation.</summary>
    public void Extract(string target, string[]? names = null) =>
        ExtractAsync(target, names).GetAwaiter().GetResult();

    /// <summary>Extract into a new directory. Empty selection means all. Folder selection includes descendants. Await completion before using the output.</summary>
    public Task ExtractAsync(string target, string[]? names = null) =>
        engine.RunAsync("extract", new { target, names });

    /// <summary>Generate a .rec sidecar after verification. Use 1 to 4 parity stripes per group. Throws ArchiveException if the engine rejects the operation.</summary>
    public void Protect(string target, int parity = 2) =>
        ProtectAsync(target, parity).GetAwaiter().GetResult();

    /// <summary>Generate a .rec sidecar after verification. Use 1 to 4 parity stripes per group. Await completion before using the output.</summary>
    public Task ProtectAsync(string target, int parity = 2) =>
        engine.RunAsync("protect", new { target, parity });

    /// <summary>Recover into a new archive using the adjacent .rec file. Fails if damage exceeds parity. Throws ArchiveException if the engine rejects the operation.</summary>
    public void Repair(string target) =>
        RepairAsync(target).GetAwaiter().GetResult();

    /// <summary>Recover into a new archive using the adjacent .rec file. Fails if damage exceeds parity. Await completion before using the output.</summary>
    public Task RepairAsync(string target) =>
        engine.RunAsync("repair", new { target });

    /// <summary>Apply ordered changes to a new single-volume archive. Local add and replace paths must be absolute. Throws ArchiveException if the engine rejects the operation.</summary>
    public void Edit(string target, Change[] changes) =>
        EditAsync(target, changes).GetAwaiter().GetResult();

    /// <summary>Apply ordered changes to a new single-volume archive. Local add and replace paths must be absolute. Await completion before using the output.</summary>
    public Task EditAsync(string target, Change[] changes) =>
        engine.RunAsync("edit", new { target, changes });

    /// <summary>Convert into a new verified archive. Throws on failure or existing output.</summary>
    public void ConvertTo(string target, int level = 5) =>
        ConvertToAsync(target, level).GetAwaiter().GetResult();

    /// <summary>Convert asynchronously using the same password. Fails if encryption is unavailable.</summary>
    public Task ConvertToAsync(string target, int level = 5) =>
        engine.RunAsync("convert", new { target, options = new { level } });

    /// <summary>Export an unencrypted single snapshot to a new file for older ZYL snapshot readers. Throws ArchiveException if the engine rejects the operation.</summary>
    public void Classic(string target) =>
        ClassicAsync(target).GetAwaiter().GetResult();

    /// <summary>Export an unencrypted single snapshot to a new file for older ZYL snapshot readers. Await completion before using the output.</summary>
    public Task ClassicAsync(string target) =>
        engine.RunAsync("classic", new { target });
}
