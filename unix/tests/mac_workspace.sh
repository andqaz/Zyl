#!/usr/bin/env bash
# Собирает отдельное тестовое приложение AppKit с настоящим ядром Go.
# Рабочая папка и все архивы изолированы внутри каталога сборки CI.
set -euo pipefail
sw_vers
xcrun --show-sdk-version
mkdir -p build/gui
work="$(mktemp -d "$PWD/build/mac-XXXXXX")"
app="$work/Zyl.app"
export SAMPLE="$work/Travel"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources/Languages" "$SAMPLE"/{Almaty,Photos,Routes}
cp windows/Zyl.Desktop/Languages/{ru,kk,en}.json "$app/Contents/Resources/Languages"
cp windows/Zyl.Desktop/Assets/*.png "$app/Contents/Resources/"
python3 - <<'PY'
import os, plistlib, zipfile
from pathlib import Path
sample = Path(os.environ['SAMPLE'])
with (sample.parent/'Zyl.app/Contents/Info.plist').open('wb') as f:
    plistlib.dump(dict(CFBundleName="Zyl", CFBundleExecutable="ZylViewer", CFBundleIdentifier="io.github.andqaz.Zyl.preview", CFBundlePackageType="APPL"), f)
with zipfile.ZipFile(sample/'Expedition.zip','w') as z:
    for name in ['Photos/Almaty.jpg','Photos/Lake.jpg','Routes/Trail.gpx','Map.pdf','Notes.txt','Budget.csv','Tracks.kml','Equipment.txt']:
        z.writestr(name, name * 128)
        (sample/name).write_text(name * 128)
PY
CGO_ENABLED=0 go build -o "$app/Contents/MacOS/zyl" ./cmd/zyl
clang -O1 -fobjc-arc -mmacosx-version-min=13 -framework AppKit -framework UniformTypeIdentifiers unix/tests/mac_workspace.m unix/task.c unix/queue.c unix/editor.c -o "$app/Contents/MacOS/ZylViewer"
codesign --force --sign - "$app/Contents/MacOS/zyl"
codesign --force --sign - "$app"
for theme in light dark; do
    THEME="$theme" "$app/Contents/MacOS/ZylViewer" -AppleLanguages '(ru)'
done
