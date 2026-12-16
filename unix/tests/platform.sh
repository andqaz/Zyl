#!/usr/bin/env bash
# Проверяет поставку с её собственным кодеком и открытие тестового ZIP в нативном окне.
set -euo pipefail
mkdir -p build/gui
fixture="$(mktemp -d "$PWD/build/platform-XXXXXX")"
trap 'rm -rf "$fixture"' EXIT
python3 -c 'import sys,zipfile; z=zipfile.ZipFile(sys.argv[1],"w"); z.writestr("Құжаттар/Отчёт.txt",b"Zyl"); z.close()' "$fixture/check.zip"
make_encrypted_gui_archives() {
    local codec="$1"
    mkdir -p "$fixture/inputs/Құжаттар"
    printf Zyl > "$fixture/inputs/Құжаттар/Отчёт.txt"
    (cd "$fixture/inputs" && "$codec" a -tzip -mem=AES256 -pfixture "$fixture/ui.zip" Құжаттар/Отчёт.txt >/dev/null &&
      "$codec" a -t7z -mhe=on -pfixture "$fixture/ui.7z" Құжаттар/Отчёт.txt >/dev/null)
}
# Большая запись удерживает настоящую операцию активной во время нажатия кнопки.
python3 - "$fixture" <<'PY'
import os, sys, zipfile
from pathlib import Path
root = Path(sys.argv[1])
with (root / "cancel.bin").open("wb") as stream:
    for _ in range(32):
        stream.write(os.urandom(1 << 20))
with zipfile.ZipFile(root / "cancel.zip", "w", zipfile.ZIP_DEFLATED) as archive:
    with archive.open("payload", "w") as payload:
        for _ in range(256):
            payload.write(bytes(1 << 20))
PY
check_cancel() {
    ZYL_TEST_CANCEL=pack "$@" "$fixture/cancel.bin"
    ZYL_TEST_CANCEL=extract "$@" "$fixture/cancel.zip"
    for output in "$fixture/cancel.bin.out.zip" "$fixture/cancel.zip.out"; do
        if [[ -e "$output" ]]; then echo "Published after cancellation: $output"; return 1; fi
    done
}
if [[ "$(uname)" == Linux ]]; then
    sudo apt-get install -y ./build/unix-release/*.deb
    ZYL_TEST_DEB="$(realpath ./build/unix-release/*.deb)" go test -count=1 -run="^TestActivatePackagedDeb$" ./cmd/zyl
    python3 unix/tests/jobs.py /usr/lib/zyl/zyl
    ZYL_REQUIRE_DENIED=1 python3 unix/tests/archive_reliability.py /usr/lib/zyl/zyl
    python3 unix/tests/mac_formats.py /usr/lib/zyl/zyl
    GDK_BACKEND=x11 GSK_RENDERER=cairo xvfb-run -a dbus-run-session -- /usr/bin/python3 -B unix/tests/gtk4_workspace.py /usr/lib/zyl
    curl -fsSL --retry 3 https://github.com/noah-nuebling/mac-mouse-fix/releases/download/3.1.0/MacMouseFixApp.zip -o "$fixture/MacMouseFixApp.zip"
    (cd "$fixture" && echo 'afee98a91e86b287cc28c652fddefeeb02e17573af0e666d1ffa542f1025308f  MacMouseFixApp.zip' | sha256sum -c -)
    /usr/lib/zyl/zyl extract "$fixture/MacMouseFixApp.zip" "$fixture/output"
    framework="$fixture/output/Mac Mouse Fix.app/Contents/Frameworks/Sparkle.framework"
    [[ -d "$framework/Resources" && -x "$framework/Sparkle" && -L "$framework/Versions/Current" ]]
    xvfb-run -a /usr/bin/python3 unix/tests/nautilus_actions.py
    xvfb-run -a bash -ec '
      /usr/bin/zyl-viewer "$1" &
      pid=$!
      trap "kill $pid 2>/dev/null || true" EXIT
      for i in {1..100}; do
        if xdotool search --name "^check.zip$" >/dev/null; then exit 0; fi
        sleep .1
      done
      exit 1
    ' _ "$fixture/check.zip"
    cc -O1 unix/tests/gtk_viewer.c unix/task.c unix/queue.c unix/editor.c -o "$fixture/gtk-check" $(pkg-config --cflags --libs gtk+-3.0 json-glib-1.0 gio-unix-2.0)
    for icon in Zyl Zip SevenZip; do ln -s "/usr/lib/zyl/$icon.png" "$fixture/$icon.png"; done
    ln -s /usr/lib/zyl/Languages "$fixture/Languages"
    ln -s /usr/lib/zyl/zyl "$fixture/zyl"
    for action in open create about; do
        ZYL_TEST_HOME="$action" GTK_USE_PORTAL=0 timeout 15s xvfb-run -a "$fixture/gtk-check" "$fixture/check.zip"
    done
    check_cancel xvfb-run -a "$fixture/gtk-check"
    make_encrypted_gui_archives /usr/lib/zyl/7zz
    for archive in "$fixture/ui.zip" "$fixture/ui.7z"; do xvfb-run -a "$fixture/gtk-check" "$archive"; done
else
    images=(build/unix-release/*.dmg)
    [[ ${#images[@]} == 1 ]]
    hdiutil verify "${images[0]}"
    mkdir -p "$fixture/volume" "$fixture/Applications"
    hdiutil attach -readonly -nobrowse -mountpoint "$fixture/volume" "${images[0]}"
    [[ "$(readlink "$fixture/volume/Applications")" == /Applications ]]
    app="$HOME/Applications/Zyl.app"
    mkdir -p "$HOME/Applications"
    [[ ! -e "$app" ]]
    ditto "$fixture/volume/Zyl.app" "$app"
    hdiutil detach "$fixture/volume"
    codesign --verify --deep --strict "$app"
    python3 unix/tests/jobs.py "$app/Contents/MacOS/zyl"
    ZYL_REQUIRE_DENIED=1 python3 unix/tests/archive_reliability.py "$app/Contents/MacOS/zyl"
    bash unix/tests/mac_update.sh "$app" "$fixture"
    bash unix/tests/mac_finder.sh "$app" "$fixture"
    cp -R "$app" "$fixture/Smoke.app"
    clang -O1 -fobjc-arc -framework AppKit -framework Quartz -framework UniformTypeIdentifiers unix/tests/mac_viewer.m unix/task.c unix/queue.c unix/editor.c -o "$fixture/Smoke.app/Contents/MacOS/ZylViewer"
    codesign --force --sign - "$fixture/Smoke.app"
    check_cancel "$fixture/Smoke.app/Contents/MacOS/ZylViewer"
    make_encrypted_gui_archives "$app/Contents/MacOS/7zz"
    for archive in "$fixture/ui.zip" "$fixture/ui.7z"; do "$fixture/Smoke.app/Contents/MacOS/ZylViewer" "$archive"; done
    for archive in "$fixture/ui.zip" "$fixture/ui.7z"; do
        "$app/Contents/MacOS/7zz" t -pfixture "$archive.export.zip" >/dev/null
    done
fi
