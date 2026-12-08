#!/usr/bin/env bash
# Проверяет поставку с её собственным кодеком и открытие тестового ZIP в нативном окне.
set -euo pipefail
fixture="$(mktemp -d)"
trap 'rm -rf "$fixture"' EXIT
python3 -c 'import sys,zipfile; z=zipfile.ZipFile(sys.argv[1],"w"); z.writestr("Құжаттар/Отчёт.txt",b"Zyl"); z.close()' "$fixture/check.zip"
if [[ "$(uname)" == Linux ]]; then
    sudo apt-get install -y ./build/unix-release/*.deb
    python3 unix/tests/jobs.py /usr/lib/zyl/zyl
    xvfb-run -a bash -ec '
      /usr/lib/zyl/Zyl "$1" &
      pid=$!
      trap "kill $pid 2>/dev/null || true" EXIT
      for i in {1..100}; do
        if xdotool search --name "^check.zip$" >/dev/null; then exit 0; fi
        sleep .1
      done
      exit 1
    ' _ "$fixture/check.zip"
    cc -O1 unix/tests/gtk_viewer.c unix/task.c unix/queue.c unix/editor.c -o "$fixture/gtk-check" $(pkg-config --cflags --libs gtk+-3.0 json-glib-1.0 gio-unix-2.0)
    ln -s /usr/lib/zyl/Languages "$fixture/Languages"
    ln -s /usr/lib/zyl/zyl "$fixture/zyl"
    xvfb-run -a "$fixture/gtk-check" "$fixture/check.zip"
else
    app="$(find build/unix-release -name Zyl.app -type d | head -1)"
    python3 unix/tests/jobs.py "$app/Contents/MacOS/zyl"
    cp -R "$app" "$fixture/Smoke.app"
    clang -O1 -fobjc-arc -framework AppKit -framework UniformTypeIdentifiers unix/tests/mac_viewer.m unix/task.c unix/queue.c unix/editor.c -o "$fixture/Smoke.app/Contents/MacOS/ZylViewer"
    codesign --force --sign - "$fixture/Smoke.app"
    "$fixture/Smoke.app/Contents/MacOS/ZylViewer" "$fixture/check.zip"
    open -a "$PWD/$app" "$fixture/check.zip"
    sleep 2
    pgrep -x ZylViewer >/dev/null
fi
