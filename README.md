# Zyl 2.1.2

Zyl is a desktop archiver for Windows, macOS and Linux. Browse archives like folders, preview files, and extract a single item or a whole project. Official builds are free for personal and business use.

[Website](https://andqaz.github.io/Zyl/) · [Download](#download) · [Benchmarks](#benchmarks) · [SDK](sdk/README.md) · [License](LICENSE)

![A ZYL archive in the Windows desktop app](docs/assets/features/en/browse.png)

## Windows self-extracting archives

Open a ZIP, 7z or ZYL archive, choose **… → Create self-extracting EXE**, then save the file. The recipient can extract it on Windows without installing Zyl. Pause and resume extraction, resolve name conflicts and review skipped files. Only run EXE files from trusted sources.

![Password prompt in Zyl SFX](docs/assets/features/en/sfx.png) ![Extraction progress](docs/assets/features/en/sfx-progress.png)

### How the Windows extractor works

An SFX file combines a Windows executable with the archive data. The recipient runs the EXE, chooses a folder and enters a password if required. Keep the original archive for other operating systems and for recipients who cannot run executables.

* **7z** — Zyl appends the existing archive to a native extractor built from the 7-Zip SFXWin sources. The compressed data is copied without recompression.
* **ZIP** — the Windows app extracts the contents into a temporary workspace and creates a 7z payload for the same extractor. Allow space for the unpacked files and the new archive. The EXE can differ in size from the ZIP.
* **ZYL** — the Rust extractor reads the embedded archive directly. An eight-byte little-endian length and an eight-byte format marker at the end locate the payload. Creation verifies it before saving. Extraction uses a temporary directory and publishes the completed folder after verification.

Only run an EXE from a trusted source. Archive integrity checks cannot establish who created the executable.

[ZYL payload reader](rust/src/sfx.rs) · [Console extraction](rust/src/bin/sfx/command.rs)

[SFX guides and screenshots in 11 languages](docs/SFX.md)

## Download

| System | Package |
|---|---|
| Windows | <a href="https://apps.microsoft.com/detail/9NCJGV5CVLP9"><img src="docs/assets/store-en.svg" height="44" alt="Get Zyl Archiver from Microsoft Store"></a> |
| Ubuntu | <a href="https://snapcraft.io/zyl-archiver"><img src="docs/assets/snap-store.svg" width="143" height="44" alt="Zyl · Ubuntu Snap Store"></a> |
| Windows x64 | [Installer EXE](https://github.com/andqaz/Zyl/releases/download/v2.1.2/Zyl-2.1.2-Windows-Setup-x64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v2.1.2/Zyl-2.1.2-Windows-Portable-x64.zip) |
| Windows ARM64 | [Installer EXE](https://github.com/andqaz/Zyl/releases/download/v2.1.2/Zyl-2.1.2-Windows-Setup-arm64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v2.1.2/Zyl-2.1.2-Windows-Portable-arm64.zip) |
| macOS, DMG | [Apple Silicon](https://github.com/andqaz/Zyl/releases/download/v2.1.2/Zyl-2.1.2-macOS-arm64.dmg) · [Intel](https://github.com/andqaz/Zyl/releases/download/v2.1.2/Zyl-2.1.2-macOS-amd64.dmg) |
| Linux, Ubuntu 26.04 | [x86-64](https://github.com/andqaz/Zyl/releases/download/v2.1.2/Zyl-2.1.2-linux-amd64.deb) · [ARM64](https://github.com/andqaz/Zyl/releases/download/v2.1.2/Zyl-2.1.2-linux-arm64.deb) |

On Windows, get Zyl Archiver from the [Microsoft Store](https://apps.microsoft.com/detail/9NCJGV5CVLP9) for automatic updates or use the installer for direct updates. For a portable installation, extract the entire ZIP and run `Zyl.Desktop.exe`. Keep the accompanying files together.

[Download SDK 2.0.0](https://github.com/andqaz/Zyl/releases/download/v2.0.0/Zyl-2.0.0-SDK.zip) · [SHA-256 checksums](https://github.com/andqaz/Zyl/releases/download/v2.1.2/SHA256SUMS)

## Benchmarks

We timed ZIP and 7z creation and extraction on **2,000 files in 40 folders** (130,841,926 bytes). Zyl 2.1.2 recorded the shortest median time in **12 of 12 comparisons** on this synthetic workload.

Times in milliseconds include startup and file I/O. Lower is better. Windows and macOS show medians of three timed runs, Ubuntu nine. Each tool extracted the same reference archive for each format.

### ZIP

| System | Operation | Zyl 2.1.2 | 7-Zip 26.06 | Platform tool | Time relative to Zyl¹ |
|---|---|---:|---:|---:|---:|
| Windows | Extract | **539.423** | 1,462.717 | Windows tar · 836.450 | 1.55× |
| Windows | Create | **68.719** | 194.417 | Windows tar · 970.555 | 14.12× |
| macOS | Extract | **118.041** | 257.924 | ditto · 527.275 | 4.47× |
| macOS | Create | **48.257** | 293.406 | ditto · 786.436 | 16.30× |
| Ubuntu | Extract | **18.414** | 117.123 | Info-ZIP · 314.074 | 17.06× |
| Ubuntu | Create | **56.867** | 592.915 | Info-ZIP · 812.140 | 14.28× |

### 7z

| System | Operation | Zyl 2.1.2 | 7-Zip 26.06 | Time relative to Zyl¹ |
|---|---|---:|---:|---:|
| Windows | Extract | **547.955** | 1,002.868 | 1.83× |
| Windows | Create | **304.037** | 1,107.814 | 3.64× |
| macOS | Extract | **124.896** | 265.785 | 2.13× |
| macOS | Create | **116.557** | 2,044.840 | 17.54× |
| Ubuntu | Extract | **122.363** | 214.514 | 1.75× |
| Ubuntu | Create | **133.826** | 1,894.769 | 14.16× |

¹ Platform tool time divided by Zyl time for ZIP, 7-Zip time divided by Zyl time for 7z. Values above 1 favor Zyl. These synthetic results depend on the data and hardware.

[Archive sizes, methodology and verification](bench/shared-212/README.md) · [Raw measurements](bench/shared-212/runs.json)

## What's new in 2.1.2

- **7z.** Zyl processes independent blocks in parallel on multiple CPU cores when creating and extracting eligible archives.
- **ZIP.** The encoder adapts its match search and Huffman blocks to executable data and improves compression of source files and documentation.
- **Compatibility.** Standard ZIP and 7z formats remain unchanged. We verified extraction with Zyl 2.1.1 and 7-Zip.

## Changes in 2.1.1

- **ZIP creation.** Zyl can compress large inputs in parallel using DEFLATE.
- **ZIP extraction.** Streaming reduces memory use on Windows for mixed archives. Linux schedules small files in batches to reduce waiting between writes.
- **Compatibility.** The ZIP format is unchanged. New tests cover truncated entries and write failures.

## Changes in 2.1.0

- **ZIP extraction.** Large files stored without compression can be written in parallel on Windows. Matching compressed streams in a batch can be decoded once while preserving separate files and timestamps.
- **7z creation.** Zyl can compress independent small files in parallel when Solid mode is off. Existing archives remain compatible.
- **Verification.** New tests cover mixed ZIP entries, corruption during parallel writes and rollback after checksum failures.

## Changes in 2.0.8

- **Windows notifications.** Choose whether clicking a notification opens the archive in Zyl or shows the result in File Explorer. Set separate actions for creation and extraction.

## Changes in 2.0.7

- **RAR compatibility.** Fixed extraction failures in older RAR4 archives using standard audio, RGB and Itanium filters.
- **Faster decoding.** Improved x86 filtering, Delta decoding and RAR5 literal decoding for small files. Independent files can reuse the decoder buffer while Solid archives retain their original dictionary.
- **Reliability.** Improved temporary folder cleanup after interrupted extraction on Linux and macOS. Checksums are verified before files are published.

## Changes in 2.0.6

- **Microsoft Store edition.** Right-click a file or folder to compress it directly. Supported archives group available commands under Zyl. The update also improves menu icons in Files and avoids duplicate commands.
- **macOS and Linux.** Maintenance builds keep the same version across platforms.

## Changes in 2.0.5

- **External drives.** On exFAT and FAT32, Zyl copies the contents of files referenced by safe internal links. It reports copied and skipped links. Directory links, unresolved targets and cycles are skipped.
- **ZIP and 7z.** Creating an archive of a folder with external symbolic links now skips those links and reports them.
- **Archive map.** Explore file types and folders on Linux and macOS. Windows follows the selected application theme. Small groups are easier to read in Quick Look.
- **Windows.** Setup asks idle Zyl windows to close before updating. Active archive operations are protected.

## Changes in 2.0.3

- 7z Solid can reuse matching sequences across adjacent blocks. This helps most with closely related files.
- ZYL can find repeated data shifted by metadata changes.
- Updated ZIP compression and extraction paths. Existing archive formats remain readable.

## Changes in 2.0.1

- **Windows.** Updated self-extracting archive dialogs in 11 languages with automatic light and dark themes.
- **Linux.** Fixed saving archives from the app when the desktop portal only grants access to one file.
- **macOS.** Maintenance release aligned with Windows and Linux.

## Changes in 2.0.0

- Windows now installs from one EXE with a built-in ZYL archive. Choose a language and file types in Options. The installer always adds Zyl to Start. Remove it from Settings → Apps → Installed apps.
- The Rust engine selects compression implementations according to the format and input. This release adds alternative codecs for DEFLATE, LZMA/LZMA2, Zstandard and BZip2. Existing archives do not need conversion.
- Refreshed help in 11 languages and measured the packaged desktop engines on Windows, macOS and Ubuntu.

## Desktop features

Zyl now creates and opens .zyl archives on Windows, macOS and Linux. Browse an indexed archive, preview a file and extract the items you need. Password protection, volumes and optional recovery data are available for ZYL.

- **Windows.** Explore the archive map by type or folder. Inspect duplicate candidates before removing a copy. The map is available in all 11 interface languages. Choose PPMd when creating a 7z archive of text files.
- **macOS.** Press Space in Finder to browse an archive with Quick Look. Expand folders and open Zyl at the selected item.
- **Linux.** Browse archives in the GTK desktop app and follow background jobs in the operations panel.
- **Engine.** The archive core is written in Rust. ZIP timestamps, ISO file dates and relative link handling have been improved. Windows retries a small file once if it changed while waiting to be read.
- **Developers.** SDK 2.0.0 includes Python, JavaScript, TypeScript and .NET clients with synchronous and asynchronous APIs. The Rust engine also supports an opt-in Solid64 mode. Use standard Solid when sharing archives with snapshot 12 readers.

## Install Zyl on macOS

![Zyl on macOS showing a ZIP archive and its inspector](docs/assets/features/en/mac-browse.png)

1. In **Apple menu → About This Mac**, check the chip. Download the **Apple Silicon** DMG for an M-series Mac or the **Intel** DMG for an Intel Mac. Zyl requires macOS 14 or later.
2. Download only from the [official Zyl release](https://github.com/andqaz/Zyl/releases/tag/v2.1.2). To verify the download, run `shasum -a 256` followed by a space and the DMG path in Terminal. Compare the result with the SHA-256 digest on GitHub.
3. Open the disk image, drag **Zyl.app** into **Applications**, eject the image and open Zyl from Applications.
4. This build has an ad hoc signature for local integrity checks. It has **no Apple Developer ID signature or notarization**. If macOS cannot verify the developer, dismiss the alert. Only if you trust the verified download, go to **System Settings → Privacy & Security**, scroll to **Security**, choose **Open Anyway** next to Zyl and confirm. On a managed Mac, this option may be unavailable.

If macOS reports malware or a damaged app, stop and check the download. Keep Gatekeeper enabled. [Apple’s guide to opening downloaded apps](https://support.apple.com/en-us/102445).

### Browse an archive in Finder with Quick Look

Use Quick Look to browse an archive without extracting it. Select the archive in Finder and press **Space**. Expand folders, select a file, then click **Open in Zyl**. Zyl opens the archive at that folder with the file selected. Drag it from Zyl to Finder to extract just that file.

![Quick Look preview of Expedition.zip with Documents and Reports expanded and Budget.csv selected](docs/assets/features/en/mac-quicklook.webp)


## Zyl for Linux

Install Zyl from the [Snap Store](https://snapcraft.io/zyl-archiver) on Ubuntu (AMD64 or ARM64), or run this command in a terminal.

```sh
sudo snap install zyl-archiver
```

Snap updates automatically. For Nautilus context menu integration, use the DEB package below.

Download the DEB for your architecture. On Ubuntu 26.04, install the local package with the system installer. Restart Files to load its extension. The native GTK 4 and Libadwaita interface includes a file preview and a floating operations panel.

![Zyl preview in GNOME](docs/assets/features/en/linux-preview.png)

## Windows

![Archive map and format comparison](docs/assets/features/en/map.png)

| Open a file without extracting the whole archive | Choose a compression level and volume size |
|---|---|
| ![CSV preview](docs/assets/features/en/preview.png) | ![Create a ZYL archive](docs/assets/features/en/create.png) |

![Active jobs in the operations center](docs/assets/features/en/center.png)

## Formats

Create ZIP, 7z, ZYL, TAR and compressed TAR variants. Browse and extract RAR archives. Image support depends on the file system and compression method. Some metadata cannot be transferred between file systems. Always keep an original until the converted archive has been verified.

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

This repository contains the Rust engine, command-line tools, SDK and documentation.
Native Windows, macOS and Linux applications are developed separately.
Download desktop installers from the release page.

With stable Rust, Cargo and a native C/C++ toolchain (MSVC on Windows), run:

```sh
cargo build --locked --release --bins --manifest-path rust/Cargo.toml
cargo test --locked --manifest-path rust/Cargo.toml --test cli --test sdk
```

The binaries are in `rust/target/release`. Keep the console SFX stub next
to `zyl-rs.exe` for Windows SFX creation. Extract using
`archive.exe --extract-to destination`. Desktop builds provide the graphical stub.

[Release history](https://github.com/andqaz/Zyl/releases)

Official builds are free for everyone, including businesses. You can use Zyl at work, deploy it internally, and sell your own output, including supported self-extracting archives. You may not sell Zyl, redistribute unofficial builds or reuse its covered source in other projects without prior written permission from Andrey Komarov.

The ZYL specification, SDK and CLI source files identified in section 1 are separately available under [MIT](sdk/LICENSE), including for commercial reuse. The engine included in compiled tools remains under the Zyl Source Available License 1.0. The MIT exception does not cover desktop apps or branding.

See the [Zyl Source Available License 1.0](LICENSE) and [contribution terms](CONTRIBUTING.md). Third-party licenses and rights already granted under [MIT through version 1.6.0](LICENSE) are unaffected.
