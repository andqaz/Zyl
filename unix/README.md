# Zyl for macOS and Linux

The desktop port uses AppKit on macOS and GTK 3 on Linux. Both front ends call
the same Zyl core and include the full 7-Zip command-line codec. The system
language selects English, Kazakh or Russian. Archive operations run outside
the UI process. A password is sent over a pipe; closing the window during an
operation cancels the job and cleans up its staging directory.

## Install

- **macOS:** unpack the ZIP for your architecture and copy Zyl.app to
  Applications. CI produces ad hoc signed development builds.
- **Ubuntu 24.04:** install the downloaded Debian package with
  `sudo apt install ./Zyl-1.0.6-linux-amd64.deb`. Use the `arm64` package
  on ARM. Open Zyl from the application launcher or the file manager’s
  **Open With** menu. The package also installs `/usr/bin/zyl`.

## Build and test

Use the Go toolchain specified in go.mod and Python 3. macOS builds require
the macOS SDK and clang. On Ubuntu install build-essential, pkg-config,
libgtk-3-dev, libjson-glib-dev and dpkg-dev. From the repository root run:

```sh
go test ./cmd/... ./internal/...
python3 unix/package.py
```

Packages are written to `build/unix-release`. The packaging script fetches a
pinned 7zz distribution and verifies its SHA-256 before adding it to the app.
The test suite checks packing, catalog listing, extracting one member, full
extraction, integrity testing, cancellation and destination collisions.
It includes ZIP and 7z fixtures with Unicode paths and passwords.

The CI integration command is `bash unix/tests/platform.sh`. On Linux it
installs the generated .deb and uses Xvfb and xdotool to check the window.
