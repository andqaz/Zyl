# Zyl for macOS and Linux

The desktop port uses AppKit on macOS and GTK 4 with Libadwaita on Linux. Both front ends call
the same Zyl core and include the full 7-Zip command-line codec. The Mac app
ships with eleven interface languages and offline guides. The GTK workspace shares all eleven interface languages. The offline Linux guide includes five GTK screenshots per language. Press F1 to open it. Archive operations run outside the UI process. Passwords
travel through a pipe.

## Supported formats in 1.8.1

- Create and extract archives and disk images: ZIP, 7z, TAR, TAR.GZ, TAR.XZ, TAR.ZST, TAR.BZ2, TAR.LZ4, CAB, ISO, DMG.
- Compress and decompress a single file: GZ, XZ, ZST, BZ2, LZ4.
- Short TAR extensions: .tgz, .txz, .tbz and .tbz2.
- Browse and extract RAR archives. ZIP and 7z also support editing entries and saving several changes at once.

## Install

- **macOS:** open the DMG for your architecture, drag Zyl.app onto Applications,
  then eject the image. CI produces ad hoc signed development builds.
- **Ubuntu 24.04:** install the downloaded Debian package with
  `sudo apt install ./Zyl-1.8.1-linux-amd64.deb`. Use the `arm64` package
  on ARM. Open Zyl from the application launcher or the file manager’s
  **Open With** menu. The package also installs `/usr/bin/zyl`.

## Build and test

Use the Go toolchain specified in go.mod, Git, Make, CMake and Python 3. macOS builds require
the macOS SDK and clang. On Ubuntu install build-essential, pkg-config,
libgtk-3-dev, libgtk-4-dev, libjson-glib-dev, dpkg-dev, python3-gi, gir1.2-gtk-4.0 and gir1.2-adw-1. From the repository root run:

```sh
go test ./cmd/... ./internal/...
python3 unix/package.py
```

Packages are written to `build/unix-release`. The package builds libdeflate and
7-Zip at pinned Git commits with the Zyl Deflate, LZMA2 and ZIP descriptor
patches. The POSIX decoder also honors legacy ZIP code pages. The optimized
Deflate encoder is statically linked and tested before packaging.

## Opening archives

Double-click an archive in the Zyl file list to browse its contents. The
preference for opening or extracting an archive applies to launches from
Finder or the Linux file manager. Use Extract in Zyl to unpack files.

## Linux workspace

Use Search to filter the current folder. In an archive, select Whole archive
to search from its root. For example, `*.csv size:>1KB date:>=2026-01-01`
finds CSV files larger than 1024 bytes modified on or after January 1, 2026.
Right-click a match and choose Open containing folder to select it in context.

ZIP and 7z edits are saved immediately by default. Enable Batch mode to review
several changes before saving. If another application replaces the archive,
Zyl checks the original file identity before writing pending changes.

### GTK checks on Wayland

On an Ubuntu desktop with GNOME Shell and dbus-run-session, run
`bash unix/tests/wayland.sh /usr/lib/zyl`. The test starts a private virtual
monitor, sends mouse and keyboard events to Mutter, and exercises the
installed workspace with XWayland disabled. Pass a staged package directory
instead to check it before installation.

With Nautilus and `7zz` installed, run
`ZYL_WAYLAND_DROP=1 bash unix/tests/wayland.sh /usr/lib/zyl`.
The test drags files, folders and mixed selections between two tiled windows,
checks ZIP and 7z contents in both directions, and saves screenshots under
`build/wayland-drop`.

Run `ZYL_ENDURANCE_ROUNDS=20 bash unix/tests/wayland.sh /usr/lib/zyl` to
exercise the queue in a single GTK process. Each round creates and extracts
ZIP, 7z, TAR, TAR.GZ and TAR.ZST archives. The test verifies file hashes,
reports idle memory and descriptor counts, then searches a 100,000-entry ZIP.

To refresh the five screenshots per language, run
`ZYL_GUIDE_LANGUAGES="en zh es fr pt ru de ja ko it kk" bash unix/tests/wayland.sh`.
Review the images in `build/gtk-guide` before copying them into
`unix/linux/help/images`. The DEB build includes the offline pages, local
scripts and styles, and checks for missing images.

## macOS workspace

Use ⌘O to browse an archive and ⌘N to start creating one. The Zyl menu
contains Settings (⌘,) and About Zyl. Use Window to open the Operation Center.
Closing the main window leaves ongoing jobs in the floating panel. Quitting
Zyl cancels running jobs.

Press ⌘F and use the search menu to switch between the current folder and the
whole archive. For example, `*.csv size:>1KB date:>=2026-01-01` matches CSV
files larger than 1024 bytes modified on or after January 1, 2026. Use Go
to locate the selected result in its parent folder.

Press Space to preview a file. The text viewer supports automatic detection
and a manual encoding override independent of the ZIP name encoding.
Quick Look handles other preview types. Nested archives open read-only up to
three levels deep, with a 256 MiB limit per nested archive.

Use Tools to convert archives, compare an archive with a folder or check a
SHA-256 manifest. Select changes from a ZIP comparison to save an updated
copy. The original stays intact.

### Testing the macOS package

Run `python3 unix/package.py --mac-arch arm64` or use `--mac-arch amd64`
for Intel. Cross-testing Intel binaries on Apple silicon requires Rosetta.
The package tests verify each executable architecture and the ad hoc signature.
For example, run the operation tests with the packaged codecs using

```sh
ZYL_TEST_APP="$PWD/build/unix-release/darwin-arm64/Zyl.app" ZYL_TEST_OPERATIONS=1 bash unix/tests/mac_workspace.sh
```

Use `ZYL_TEST_LARGE=1` for search and cancellation on 100,000 entries,
`ZYL_TEST_MENU=1` for menu commands or `ZYL_TEST_LANGUAGES=1` for locale
selection, restart and layout checks. Screenshots are saved in `build/gui`.

## Archive window

Enable **Batch mode**, drag in files or folders and queue additions, deletions,
replacements and renames. **Save (N)** verifies the candidate and replaces the
original once. Cancellation retains pending operations. Solid 7z archives may
require recompression. Double-click a file to edit a working copy, or select
multiple items and use **Extract selected**. Folder navigation, search, code
pages, collision handling, preferences and file-manager integration are
described in the bundled [English](help/en.html), [Russian](help/ru.html)
and [Kazakh](help/kk.html) guides.

Run `bash unix/tests/platform.sh` on a target OS after packaging. It tests the
installed CLI, native UI, encrypted batch saving and cancellation, all three
collision choices, legacy names and ZIP64. macOS additionally exercises a
bundle upgrade in a disposable directory. Finder Services and Nautilus are the
supported file-manager integrations. Automatic Linux updates install the verified DEB payload under the user’s data directory. The system launcher selects it when it is newer than the installed DEB. A manual system package upgrade uses apt.

## Повтор очереди без изменения интерфейса

Команда `zyl desktop-job queue /path/jobs.json` принимает JSON-массив заданий.
Как и у остальных команд desktop-job, родитель держит stdin открытым до завершения.
Закрытие канала отменяет работу. Пример плана для локальных файлов без пароля

```json
[
  {"operation":"pack","source":"/data/docs","output":"/data/docs.zip"},
  {"operation":"convert","source":"/data/docs.zip","output":"/data/docs.7z"},
  {"operation":"extract","source":"/data/docs.7z","output":"/data/copy"}
]
```

Используйте доверенный план с абсолютными путями и новыми выходными именами.
При конвертации требуется место для распакованных данных и нового архива.
Повтор с тем же планом пропускает успешные задания по отметкам в `jobs.json.done`.
Для нового запуска с изменёнными источниками используйте другой файл плана и новые пути назначения.
