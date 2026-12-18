# Zyl 1.8.1

**A fast, free archiver for Windows, macOS and Linux.** Compress a project, inspect a disk image or recover a single file from an archive. Zyl adjusts parallel work to the available CPU and memory.

[Download](#download) · [What's new](#whats-new-in-181) · [ZYL format](#the-zyl-archive-format) · [ZIP benchmarks](#zip-performance) · [Website](https://andqaz.github.io/Zyl/) · [License](LICENSE)

![Zyl on Windows showing an open ZIP archive, folder navigation and archive details](docs/screenshots/160/en-browse.webp)

## Download

| System | Package |
|---|---|
| Windows | <a href="https://apps.microsoft.com/detail/9N7LX0B2LGSR"><img src="https://get.microsoft.com/images/en-us%20dark.svg" height="44" alt="Get Zyl from Microsoft Store"></a> |
| Windows x64 | [Installer EXE](https://github.com/andqaz/Zyl/releases/download/v1.8.1/Zyl-1.8.1-Windows-Setup-x64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v1.8.1/Zyl-1.8.1-Windows-Portable-x64.zip) |
| Windows ARM64 | [Installer EXE](https://github.com/andqaz/Zyl/releases/download/v1.8.1/Zyl-1.8.1-Windows-Setup-arm64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v1.8.1/Zyl-1.8.1-Windows-Portable-arm64.zip) |
| macOS, DMG | [Apple Silicon](https://github.com/andqaz/Zyl/releases/download/v1.8.1/Zyl-1.8.1-macOS-arm64.dmg) · [Intel](https://github.com/andqaz/Zyl/releases/download/v1.8.1/Zyl-1.8.1-macOS-amd64.dmg) |
| Linux, Ubuntu 24.04 | [x86-64](https://github.com/andqaz/Zyl/releases/download/v1.8.1/Zyl-1.8.1-linux-amd64.deb) · [ARM64](https://github.com/andqaz/Zyl/releases/download/v1.8.1/Zyl-1.8.1-linux-arm64.deb) |

[Microsoft Store](https://apps.microsoft.com/detail/9N7LX0B2LGSR) updates are released separately. On Windows, choose Microsoft Store for Store-managed updates or the installer for direct updates. For a portable installation, extract the entire ZIP and run `Zyl.Desktop.exe`. Keep the accompanying files together.

## What's new in 1.8.1

- **[Linux desktop](#zyl-for-linux).** Browse archives in GTK 4, drag files to and from Nautilus, and follow parallel jobs in the floating operations panel. The offline guide includes screenshots in 11 languages.
- **Linux and macOS.** Save comparison reports as JSON, choose an encoding for older ZIP filenames and skip unsupported links during extraction after reviewing the warning.
- **Windows.** When a folder blocks writes, the standard Store build offers another destination for the completed output.

## Install Zyl on macOS

![Zyl on macOS showing a ZIP archive and its inspector](unix/macos/help/images/en-archive.png)

1. In **Apple menu → About This Mac**, check the chip. Download the **Apple Silicon** DMG for an M-series Mac or the **Intel** DMG for an Intel Mac. Zyl requires macOS 13 or later.
2. Download only from the [official Zyl release](https://github.com/andqaz/Zyl/releases/tag/v1.8.1). To verify the download, run `shasum -a 256` followed by a space and the DMG path in Terminal. Compare the result with the SHA-256 digest on GitHub.
3. Open the disk image, drag **Zyl.app** into **Applications**, eject the image and open Zyl from Applications.
4. This build has an ad hoc signature for local integrity checks. It has **no Apple Developer ID signature or notarization**. If macOS cannot verify the developer, dismiss the alert. Only if you trust the verified download, go to **System Settings → Privacy & Security**, scroll to **Security**, choose **Open Anyway** next to Zyl and confirm. On a managed Mac, this option may be unavailable.

If macOS reports malware or a damaged app, stop and check the download. Keep Gatekeeper enabled. [Apple’s guide to opening downloaded apps](https://support.apple.com/en-us/102445).

### Browse an archive in Finder with Quick Look

**Coming to macOS.** The preview build lets you browse an archive without extracting it. Select the archive in Finder and press **Space**. Expand folders, select a file, then click **Open in Zyl**. Zyl opens the archive at that folder with the file selected. Drag it from Zyl to Finder to extract just that file.

![Quick Look preview of Expedition.zip with Documents and Reports expanded and Budget.csv selected](docs/assets/features/en/mac-quicklook.webp)

### Mac performance

On a MacBook Pro with M1 Pro, extracting a ZIP with 100,000 files took **4.405 s** with the Zyl engine and **22.040 s** with Apple Archive Utility. These are medians of three runs on one machine. The Apple timing includes app launch. [See the method, the 7z results and limitations](bench/mac-180.md).

Zyl remains free for personal and business use under the [Zyl Source Available License 1.0](LICENSE). Selling or bundling Zyl requires prior written permission from Andrey Komarov. You can inspect the source, report issues and [contribute improvements](CONTRIBUTING.md).

## Zyl for Linux

The Linux app in 1.8.1 uses GTK 4 and Libadwaita. Open an archive like a folder, search its subfolders and press **Space** to preview a file. Drag a selection into GNOME Files (Nautilus) to extract it, or drag files and folders into an open ZIP or 7z archive to add them.

![Zyl on Ubuntu showing a text file inside Expedition.zip](unix/linux/help/images/en-preview.png)

For a large project, split an archive into volumes, set a password and verify the result after compression. The floating operations panel lets you pause one job while the others continue. Closing the panel keeps the jobs running.

| Create an archive | Monitor background jobs |
|:--|:--|
| ![Compression and password options on Ubuntu](unix/linux/help/images/en-create.png) | ![Two archive jobs in the floating operations panel](unix/linux/help/images/en-floating.png) |

Press **F1** for the illustrated offline guide in 11 languages. In **Settings** (`Ctrl+,`), choose whether opening an archive from Files starts extraction or opens the archive in Zyl.

## Windows features

**Windows has a new WinUI 3 interface.** Browse folders and archives in one window. Use Back and Forward to retrace your steps, press **Ctrl+L** to edit the path or **Space** to preview a text file or image. Open a nested archive directly for reading. The Windows app includes offline help in 11 languages.

- **Batch conversion.** Select several archives and convert them to ZIP or 7z. Zyl checks available space and verifies the result while keeping the originals.
- **Operations center.** See progress, elapsed time and the current file across parallel tasks. Pause, resume or cancel a task. After an interruption, retry failed jobs from the beginning without repeating successful jobs. Passwords are never stored for retries.
- **Folder verification.** Create a SHA-256 manifest before moving a project. Compare it with the destination to identify changed, missing and extra files.
- **Explorer integration.** Start compression from the context menu or extract an archive with a double-click. Prefer to browse first? Change the default in Settings.

| Create an archive | Customize the workspace |
|:--|:--|
| ![Compression, split volumes and password options in light mode](docs/screenshots/160/en-create.webp) | ![Theme, language and startup folder in dark mode](docs/screenshots/160/en-settings.webp) |

The Mac app uses AppKit and the Linux app uses GTK. The desktop apps and command-line tools share the archive engine. Interface features vary by platform.

## The ZYL archive format

**ZYL 0.17 is experimental and is not included in the 1.8.1 downloads.** We are developing the `.zyl` format for large folders where you may need just one file later. ZYL compresses data in blocks and indexes file paths, so the reader can jump to a file without unpacking the entire archive. The dense mode groups similar records to compress repeated names and metadata.

On a Windows PC with 24 logical processors, creating a ZYL archive of **100,000 mixed files** took **1.58 seconds** and about **37 MiB** of peak memory. The same files took **5.80 seconds** and about **436 MiB** with 7z Solid. The archives differed in size by less than 1%.

| CPU limit | Format | Create | Extract | Peak RAM during creation | Archive size |
|---:|:---|---:|---:|---:|---:|
| 24 | **ZYL 0.17 dense** | **1.58 s** | **27.66 s** | **37.03 MiB** | **35.50 MB** |
| 24 | 7z Solid · LZMA2 | 5.80 s | 28.99 s | 436.08 MiB | 35.71 MB |
| 2 | **ZYL 0.17 dense** | **3.80 s** | **26.39 s** | **27.75 MiB** | **35.47 MB** |
| 2 | 7z Solid · LZMA2 | 5.99 s | 27.55 s | 429.80 MiB | 35.71 MB |

One complete run per format and CPU limit on the same Core Ultra 9 285K with an internal SSD. Both used level 5. All extracted files passed SHA-256 verification. Results vary with file contents, hardware and caching. [Test details and exact results](bench/zyl-017-comparison.md) · [Interactive chart](https://andqaz.github.io/Zyl/?platform=windows&section=speed&lang=en)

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

See the [Zyl Source Available License 1.0](LICENSE) and [contribution terms](CONTRIBUTING.md). Third-party licenses and rights already granted under [MIT through version 1.6.0](LICENSE#L52-L57) are unaffected.
