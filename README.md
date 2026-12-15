# Zyl 1.7.0

**A fast, free archiver for Windows, macOS and Linux.** Compress a project, inspect a disk image or recover a single file from an archive. Zyl adjusts parallel work to the available CPU and memory.

[Download](#download) · [What's new](#whats-new-in-161) · [Benchmarks](#zip-performance) · [Website](https://andqaz.github.io/Zyl/) · [License](LICENSE)

![Zyl on Windows showing an open ZIP archive, folder navigation and archive details](docs/screenshots/160/en-browse.webp)

## Download

| System | Package |
|---|---|
| Windows | <a href="https://apps.microsoft.com/detail/9N7LX0B2LGSR"><img src="https://get.microsoft.com/images/en-us%20dark.svg" height="44" alt="Get Zyl from Microsoft Store"></a> |
| Windows x64 | [Installer EXE](https://github.com/andqaz/Zyl/releases/download/v1.7.0/Zyl-1.7.0-Windows-Setup-x64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v1.7.0/Zyl-1.7.0-Windows-Portable-x64.zip) |
| Windows ARM64 | [Installer EXE](https://github.com/andqaz/Zyl/releases/download/v1.7.0/Zyl-1.7.0-Windows-Setup-arm64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v1.7.0/Zyl-1.7.0-Windows-Portable-arm64.zip) |
| macOS, DMG | [Apple Silicon](https://github.com/andqaz/Zyl/releases/download/v1.7.0/Zyl-1.7.0-macOS-arm64.dmg) · [Intel](https://github.com/andqaz/Zyl/releases/download/v1.7.0/Zyl-1.7.0-macOS-amd64.dmg) |
| Linux, Ubuntu 24.04 | [x86-64](https://github.com/andqaz/Zyl/releases/download/v1.7.0/Zyl-1.7.0-linux-amd64.deb) · [ARM64](https://github.com/andqaz/Zyl/releases/download/v1.7.0/Zyl-1.7.0-linux-arm64.deb) |

[Microsoft Store](https://apps.microsoft.com/detail/9N7LX0B2LGSR) updates are released separately. On Windows, choose Microsoft Store for Store-managed updates or the installer for direct updates. For a portable installation, extract the entire ZIP and run `Zyl.Desktop.exe`. Keep the accompanying files together.

## What's new in 1.7.0

Compare an archive with a folder before restoring a backup or replacing a project.

- In Windows, select an archive or open it and choose **… → Compare archive with folder…**. Zyl uses SHA-256 to check file contents without extracting them to disk.
- See changed, missing and extra items, including empty folders. Export the complete report as JSON. Comparison leaves your files untouched.
- Compare ZIP, 7z, RAR and supported TAR archives. Password-protected ZIP, 7z and RAR files and multi-volume ZIP, 7z and RAR sets are supported.
- On macOS and Linux, use `zyl compare -- Documents.zip Documents` in the terminal. The desktop interfaces are unchanged.

Zyl remains free for personal and business use under the [Zyl Source Available License 1.0](LICENSE). Selling or bundling Zyl requires prior written permission from Andrey Komarov. You can inspect the source, report issues and [contribute improvements](CONTRIBUTING.md).

## Windows features

**Windows has a new WinUI 3 interface.** Browse folders and archives in one window. Use Back and Forward to retrace your steps, press **Ctrl+L** to edit the path or **Space** to preview a text file or image. Open a nested archive directly for reading. The Windows app includes offline help in 11 languages.

- **Batch conversion.** Select several archives and convert them to ZIP or 7z. Zyl checks available space and verifies the result while keeping the originals.
- **Operations center.** See progress, elapsed time and the current file across parallel tasks. Pause, resume or cancel a task. After an interruption, retry failed jobs from the beginning without repeating successful jobs. Passwords are never stored for retries.
- **Folder verification.** Create a SHA-256 manifest before moving a project. Compare it with the destination to identify changed, missing and extra files.
- **Explorer integration.** Start compression from the context menu or extract an archive with a double-click. Prefer to browse first? Change the default in Settings.

| Create an archive | Customize the workspace |
|:--|:--|
| ![Compression, split volumes and password options in light mode](docs/screenshots/160/en-create.webp) | ![Theme, language and startup folder in dark mode](docs/screenshots/160/en-settings.webp) |

macOS and Linux retain their native AppKit and GTK interfaces. The desktop apps and command-line tools share the archive engine. Interface features vary by platform.

## ZIP performance

How long does it take to archive a project with **2,000 files**? These charts compare Zyl 1.6.0, 7-Zip 26.06 and the Windows `tar.exe` command. Each bar shows the median of six timed runs after one warm-up. Each extraction reads the same ZIP. Every run checks file paths and SHA-256 hashes.

![ZIP creation and extraction on the full Windows x64 profile](docs/assets/zip-160-full.svg)

![ZIP creation and extraction under a two-CPU limit and a 1 GiB job memory limit](docs/assets/zip-160-limited.svg)

Both profiles use the same Windows PC. The second limits CPU affinity and memory. File contents, disk speed and caching affect results. [See archive sizes, raw measurements and test commands](bench/zip-160.md).

## Formats

| Operation | Formats |
|:--|:--|
| Create and extract | ZIP, 7z, TAR, TAR.GZ, TAR.XZ, TAR.ZST, TAR.BZ2, TAR.LZ4, CAB |
| Compress one file | GZ, XZ, ZST, BZ2, LZ4 |
| Browse and extract | RAR, ISO, UDF, DMG, WIM and supported IMG filesystems |
| Create a self-extracting EXE | Windows, using the 7z SFX module |

Zyl detects formats from file contents, recognizes legacy ZIP filename encodings and supports split ZIP and 7z archives. RAR support is read-only.

## Command line

Create and verify an archive, then extract it into a new directory.

```sh
zyl pack -verify project project.zip
zyl extract project.zip restored
```

Save the manifest outside the source folder, then check the restored files.

```sh
zyl hash -create-manifest project > project.sha256.json
zyl hash -compare project.sha256.json restored
```

## Project

[Windows build and features](windows/WinUIPrototype/README.md) · [macOS and Linux builds](unix/README.md) · [Release history](https://github.com/andqaz/Zyl/releases)

Official builds are free for everyone, including businesses. You can use Zyl at work, deploy it internally, and sell your own output, including supported self-extracting archives. You may not sell Zyl, redistribute unofficial builds or reuse its covered source in other projects without prior written permission from Andrey Komarov.

See the [Zyl Source Available License 1.0](LICENSE) and [contribution terms](CONTRIBUTING.md). Third-party licenses and rights already granted under [MIT through version 1.6.0](https://github.com/andqaz/Zyl/blob/v1.6.0/LICENSE) are unaffected.
