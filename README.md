# Zyl 2.0.0

Zyl is a desktop archiver for Windows, macOS and Linux. Browse archives like folders, preview files, and extract a single item or a whole project. Official builds are free for personal and business use.

[Website](https://andqaz.github.io/Zyl/) · [Download](#download) · [Benchmarks](bench/release-200/README.md) · [SDK](sdk/README.md) · [License](LICENSE)

![A ZYL archive in the Windows desktop app](docs/assets/features/en/browse.png)

## Download

| System | Package |
|---|---|
| Windows | <a href="https://apps.microsoft.com/detail/9N7LX0B2LGSR"><img src="https://get.microsoft.com/images/en-us%20dark.svg" height="44" alt="Get Zyl from Microsoft Store"></a> |
| Windows x64 | [Installer EXE](https://github.com/andqaz/Zyl/releases/download/v2.0.0/Zyl-2.0.0-Windows-Setup-x64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v2.0.0/Zyl-2.0.0-Windows-Portable-x64.zip) |
| Windows ARM64 | [Installer EXE](https://github.com/andqaz/Zyl/releases/download/v2.0.0/Zyl-2.0.0-Windows-Setup-arm64.exe) · [Portable ZIP](https://github.com/andqaz/Zyl/releases/download/v2.0.0/Zyl-2.0.0-Windows-Portable-arm64.zip) |
| macOS, DMG | [Apple Silicon](https://github.com/andqaz/Zyl/releases/download/v2.0.0/Zyl-2.0.0-macOS-arm64.dmg) · [Intel](https://github.com/andqaz/Zyl/releases/download/v2.0.0/Zyl-2.0.0-macOS-amd64.dmg) |
| Linux, Ubuntu 26.04 | [x86-64](https://github.com/andqaz/Zyl/releases/download/v2.0.0/Zyl-2.0.0-linux-amd64.deb) · [ARM64](https://github.com/andqaz/Zyl/releases/download/v2.0.0/Zyl-2.0.0-linux-arm64.deb) |

[Microsoft Store](https://apps.microsoft.com/detail/9N7LX0B2LGSR) updates are released separately. On Windows, choose Microsoft Store for Store-managed updates or the installer for direct updates. For a portable installation, extract the entire ZIP and run `Zyl.Desktop.exe`. Keep the accompanying files together.

[Download SDK 2.0.0](https://github.com/andqaz/Zyl/releases/download/v2.0.0/Zyl-2.0.0-SDK.zip) · [SHA-256 checksums](https://github.com/andqaz/Zyl/releases/download/v2.0.0/SHA256SUMS)

## What's new in 2.0.0

- Windows now installs from one EXE with a built-in ZYL archive. Choose a language and file types in Options. The installer always adds Zyl to Start. Remove it from Settings → Apps → Installed apps. [Deployment options](windows/installer/README.md)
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
2. Download only from the [official Zyl release](https://github.com/andqaz/Zyl/releases/tag/v2.0.0). To verify the download, run `shasum -a 256` followed by a space and the DMG path in Terminal. Compare the result with the SHA-256 digest on GitHub.
3. Open the disk image, drag **Zyl.app** into **Applications**, eject the image and open Zyl from Applications.
4. This build has an ad hoc signature for local integrity checks. It has **no Apple Developer ID signature or notarization**. If macOS cannot verify the developer, dismiss the alert. Only if you trust the verified download, go to **System Settings → Privacy & Security**, scroll to **Security**, choose **Open Anyway** next to Zyl and confirm. On a managed Mac, this option may be unavailable.

If macOS reports malware or a damaged app, stop and check the download. Keep Gatekeeper enabled. [Apple’s guide to opening downloaded apps](https://support.apple.com/en-us/102445).

### Browse an archive in Finder with Quick Look

Use Quick Look to browse an archive without extracting it. Select the archive in Finder and press **Space**. Expand folders, select a file, then click **Open in Zyl**. Zyl opens the archive at that folder with the file selected. Drag it from Zyl to Finder to extract just that file.

![Quick Look preview of Expedition.zip with Documents and Reports expanded and Budget.csv selected](docs/assets/features/en/mac-quicklook.webp)


## Zyl for Linux

Download the DEB for your architecture. On Ubuntu 26.04, install the local package with the system installer. Restart Files to load its extension. The native GTK 4 and Libadwaita interface includes a file preview and a floating operations panel.

![Zyl preview in GNOME](docs/assets/features/en/linux-preview.png)

## Windows

![Archive map and format comparison](docs/assets/features/en/map.png)

| Open a file without extracting the whole archive | Choose a compression level and volume size |
|---|---|
| ![CSV preview](docs/assets/features/en/preview.png) | ![Create a ZYL archive](docs/assets/features/en/create.png) |

![Active jobs in the operations center](docs/assets/features/en/center.png)

## Performance

On 2,000 files, Zyl created a ZIP in **0.091 s** on Windows, compared with **0.225 s** for 7-Zip and **0.977 s** for Windows tar. Extracting the same reference ZIP took **0.535 s**, **1.404 s** and **0.933 s**, respectively.

On a MacBook Pro M1 Pro, Zyl extracted its ZIP in **0.129 s**, compared with **0.553 s** for ditto. On an Ubuntu VM with two logical processors, Zyl created a ZYL archive in **0.218 s** and 7-Zip created a smaller solid 7z archive in **1.872 s**. Results depend on the files and hardware.

[Inputs, raw results, scripts and test conditions](bench/release-200/README.md)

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

[Windows build and features](windows/WinUIPrototype/README.md) · [macOS and Linux builds](unix/README.md) · [Release history](https://github.com/andqaz/Zyl/releases)

Official builds are free for everyone, including businesses. You can use Zyl at work, deploy it internally, and sell your own output, including supported self-extracting archives. You may not sell Zyl, redistribute unofficial builds or reuse its covered source in other projects without prior written permission from Andrey Komarov.

The ZYL format and SDK files identified in section 1 are separately available under [MIT](sdk/LICENSE), including for commercial reuse. This exception does not cover the desktop apps or branding.

See the [Zyl Source Available License 1.0](LICENSE) and [contribution terms](CONTRIBUTING.md). Third-party licenses and rights already granted under [MIT through version 1.6.0](LICENSE) are unaffected.
