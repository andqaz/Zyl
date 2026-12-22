# ZYL Archive SDK 2.0.0

Use the local Rust transport with Python 3.9+, JavaScript or TypeScript, and .NET 8. The bindings accept an explicit absolute path to the trusted engine. Each call starts one process. No desktop installation or network connection is needed at runtime.

The first-party bindings and format documentation in this directory use the [MIT license](LICENSE). The Rust engine linked into the MIT-licensed transport has separate [license terms](../LICENSE). Third-party notices remain applicable. Keep the engine separate from your own packages and review redistribution terms before shipping it.

## Install

Choose the engine for your system under engines. On Unix, set its executable bit if the ZIP tool did not preserve it. Install the client from the packages directory.

```sh
python -m pip install ./packages/zyl_archive_sdk-2.0.0-py3-none-any.whl
npm install ./packages/zyl-archive-sdk-2.0.0.tgz
dotnet add MyApp.csproj package Zyl.Sdk --version 2.0.0 --source ./packages
```

## Choose a dictionary

The default creates snapshot 12. Set solid for compatible grouped compression. Use solid64 only when every reader supports snapshot 13. Binary requires level 9 and a Solid mode. Call classic on a plain single-volume snapshot to make a separate snapshot 12 copy. Always verify the result with the intended reader.

```python
await archive.create_async("project", level=9, solid64=True, binary=True)
```

```js
await archive.create("project", { level: 9, solid64: true, binary: true })
```

```csharp
await archive.CreateAsync("project", new CreateOptions(Level: 9) { Solid64 = true, Binary = true });
```

## Rust development build

In the desktop checkout, build the Rust transport with
`cargo build --release --locked --manifest-path rust/Cargo.toml --bin zyl-sdk-rs`.
Pass its absolute path to the Python, Node.js or .NET client. It accepts
the JSON operations described in FORMAT.md over standard input. Rust engine 0.25 also
accepts `convert` with a new target filename and `options.level` (0–9).
Python exposes `convert` and `convert_async`, Node exposes `convertSync` and
`convert`, and .NET exposes `ConvertTo` and `ConvertToAsync`. These methods
require the Rust engine. A supplied password protects both input and output.
Choose ZIP or 7z for encrypted streaming conversion. Metadata support depends
on the destination format. Some conversions require temporary disk space.

The native Rust API in `zyl_rs::sdk` can also be used in the desktop checkout.
It is part of the desktop crate. The separate source export does not include
the whole desktop engine. See the repository license for the exact scope.

```rust
use zyl_rs::sdk::{Archive, Options};

async fn inspect() -> anyhow::Result<()> {
    let snapshot = Archive::open("backup.zyl");
    snapshot.run(|a| a.create("input".as_ref(), Options::default())).await?;
    snapshot.run(|archive| archive.verify()).await?;
    snapshot.visit(|entry| {
        println!("{} {}", entry.size, entry.path);
        Ok(())
    })?;
    let first = snapshot.run(|archive| archive.read_range("notes.txt", 0, 4)).await?;
    assert_eq!(first.len(), 4);
    Ok(())
}
```

Use `copy` or `copy_range` to stream to a writer. Only `read_range` has the
64 MiB allocation limit. A successful range read validates the blocks it uses.
Run `verify` to check the entire archive. Names and streamed data are provisional
until the operation succeeds. The `run` method accepts any owned operation,
executes it on a worker, and returns a runtime-independent future. Dropping
the future does not cancel an operation already in progress.

## Python

```python
import asyncio
from pathlib import Path
from zyl_sdk import Archive

archive = Archive("project.zyl", Path("/opt/zyl/zyl-sdk-rs"))
archive.create("project", level=5, verify=True)
print(archive.list())

async def restore():
    await archive.verify_async()
    await archive.extract_async("restored", ["docs"])

asyncio.run(restore())
```

## JavaScript and TypeScript

```js
import { Archive } from "zyl-archive-sdk";

const archive = new Archive("project.zyl", { engine: "/opt/zyl/zyl-sdk-rs" });
archive.verifySync();
const files = await archive.list();
const first = files.find(item => !item.directory && !item.special && item.size > 0);
if (first) {
  const prefix = await archive.readRange(first.path, 0, Math.min(first.size, 4096));
  console.log(prefix.length);
}
await archive.extract("copy", ["docs"]);
```

## C#

```csharp
using Zyl.Sdk;

var archive = new Archive("project.zyl", @"C:\Tools\Zyl\zyl-sdk-rs.exe");
archive.Verify();
foreach (var item in await archive.ListAsync())
    Console.WriteLine(item.Path);
await archive.ExtractAsync("documents", ["docs"]);
```

## API

| Operation | C# | Python | Node.js |
|---|---|---|---|
| Archive a source file or directory | Create | create | create |
| Inspect paths, sizes and timestamps | List | list | list |
| Validate the whole archive | Verify | verify | verify |
| Read bytes by member path, offset and length | ReadRange | read_range | readRange |
| Extract all or selected names | Extract | extract | extract |
| Write a separate parity file | Protect | protect | protect |
| Recover to a new archive | Repair | repair | repair |
| Apply ordered changes to a new archive | Edit | edit | edit |
| Convert to another format | ConvertTo | convert | convert |
| Convert a plain snapshot for older readers | Classic | classic | classic |

C# adds **Async**, Python adds **_async**. Node methods return promises, synchronous methods add **Sync**. For managed bindings a call starts one process. Limit concurrency for large archives. Cancelling an await or abandoning a channel does not roll back a running operation.

### Creating and reading

- Give Create a source file or directory and a new output path outside it. Level 0 stores, levels 1–9 compress, 5 is the default. The managed clients request verification by default.
- Dense is opt-in. Do not use it at level 0 or for readers that lack extended frames. Classic converts one unencrypted snapshot to regular 0.12 framing without unpacking the tree.
- Set volumeBytes (Python volume_bytes) to at least 1024 for numbered parts. Keep all parts together and open the first .001. Recovery writes a .rec sidecar. Save it separately and return it beside the archive before Repair. Protect accepts parity 1–4 on an existing healthy archive. Repair is limited by available parity and always needs a new target.
- Resume an interrupted creation with the same source, destination, password and settings. Keep the .partial-rs directory until the job succeeds. Never edit a partial journal manually.
- Supply a password explicitly via password= in Python, the password option in Node.js or the third constructor argument in C#. Omit it for unencrypted creation. Use 1–4096 UTF-8 bytes without CR, LF or NUL. Do not log requests or store real passwords in source. The managed clients send passwords through stdin, never through shell arguments. Managed strings cannot guarantee immediate erasure.
- Extract needs a new directory. Omitted or empty selection means **everything**. Member names are relative slash-separated paths. Do not pass an empty result of a filter if the intent is to extract nothing. Privileged metadata is not restored by these methods.
- ReadRange returns at most 64 MiB per request. Loop over explicit offsets for larger files. Verify before relying on the entire archive. Range reads check the relevant frames only. List builds a complete UTF-8 catalog in memory. Node responses are capped at 128 MiB.

### Edit plans

```python
archive.edit("revised.zyl", [
    {"op": "folder", "name": "published"},
    {"op": "copy", "name": "docs/notes.txt", "target": "published/notes.txt"},
    {"op": "rename", "name": "published/notes.txt", "target": "published/readme.txt"},
])
```

Operations run in order. file and folder create empty entries. delete removes a member or subtree. add, replace and merge read a trusted **absolute local path** supplied as target and import it under name. Do not execute untrusted edit plans. The source remains untouched. Use a single .zyl without a .rec sidecar. Encrypted input produces encrypted output. Rewriting may change the compression profile.

### Errors and testing

Python ArchiveError, Node ArchiveError and .NET ArchiveException expose code (Code in C#). Values are authentication, exists, not_found, permission, corrupt, invalid or archive. Process startup and transport failures can also raise platform exceptions. Never use partial results after failure. Apply operating-system resource limits when accepting untrusted archives.

```sh
python tests/python_test.py /absolute/path/to/zyl-sdk-rs
node tests/node_test.mjs /absolute/path/to/zyl-sdk-rs
dotnet run --project tests/DotnetSmoke.csproj -- /absolute/path/to/zyl-sdk-rs
```

See [FORMAT.md](FORMAT.md) for framing, compatibility and the process protocol.
