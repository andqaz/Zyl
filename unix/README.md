# Zyl for macOS and Linux

The desktop port uses AppKit on macOS and GTK 3 on Linux. Both front ends call
the same Zyl core and include the full 7-Zip command-line codec. The system
language selects English, Kazakh or Russian. Archive operations run outside
the UI process. A password is sent over a pipe; closing the window during an
operation cancels the job and cleans up its staging directory.

## Supported formats in 1.6.1

- Create and extract archives and disk images: ZIP, 7z, TAR, TAR.GZ, TAR.XZ, TAR.ZST, TAR.BZ2, TAR.LZ4, CAB, ISO, DMG.
- Compress and decompress a single file: GZ, XZ, ZST, BZ2, LZ4.
- Short TAR extensions: .tgz, .txz, .tbz and .tbz2.
- Browse and extract RAR archives. ZIP and 7z also support editing entries and saving several changes at once.

## Install

- **macOS:** open the DMG for your architecture, drag Zyl.app onto Applications,
  then eject the image. CI produces ad hoc signed development builds.
- **Ubuntu 24.04:** install the downloaded Debian package with
  `sudo apt install ./Zyl-1.6.1-linux-amd64.deb`. Use the `arm64` package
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
