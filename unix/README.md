# Zyl for macOS and Linux

The desktop port uses AppKit on macOS and GTK 3 on Linux. Both front ends call
the same Zyl core and include the full 7-Zip command-line codec. The Mac app
ships with eleven interface languages and offline guides. GTK uses English,
Kazakh or Russian. Archive operations run outside the UI process. Passwords
travel through a pipe.

## Supported formats in 1.8.0

- Create and extract archives and disk images: ZIP, 7z, TAR, TAR.GZ, TAR.XZ, TAR.ZST, TAR.BZ2, TAR.LZ4, CAB, ISO, DMG.
- Compress and decompress a single file: GZ, XZ, ZST, BZ2, LZ4.
- Short TAR extensions: .tgz, .txz, .tbz and .tbz2.
- Browse and extract RAR archives. ZIP and 7z also support editing entries and saving several changes at once.

## Install

- **macOS:** open the DMG for your architecture, drag Zyl.app onto Applications,
  then eject the image. CI produces ad hoc signed development builds.
- **Ubuntu 24.04:** install the downloaded Debian package with
  `sudo apt install ./Zyl-1.8.0-linux-amd64.deb`. Use the `arm64` package
  on ARM. Open Zyl from the application launcher or the file manager’s
  **Open With** menu. The package also installs `/usr/bin/zyl`.

## Build and test

Use the Go toolchain specified in go.mod, Git, Make, CMake and Python 3. macOS builds require
the macOS SDK and clang. On Ubuntu install build-essential, pkg-config,
libgtk-3-dev, libjson-glib-dev and dpkg-dev. From the repository root run:

```sh
go test ./cmd/... ./internal/...
python3 unix/package.py
```

Packages are written to `build/unix-release`. The package builds libdeflate and
7-Zip at pinned Git commits with the Zyl Deflate, LZMA2 and ZIP descriptor
patches. The POSIX decoder also honors legacy ZIP code pages. The optimized
Deflate encoder is statically linked and tested before packaging.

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
