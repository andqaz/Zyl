#!/usr/bin/env bash
# Собирает отдельное тестовое приложение AppKit с настоящим ядром Go.
# Рабочая папка и все архивы изолированы внутри каталога сборки CI.
set -euo pipefail
sw_vers
xcrun --show-sdk-version
mkdir -p build/gui
work="$(mktemp -d "$PWD/build/mac-XXXXXX")"
export OP="$work"
export TMPDIR="$work"
# Захваты остаются в build/gui, рабочие данные принадлежат этому запуску.
cleanup_workspace() {
    python3 -B - <<'PY'
import os, shutil
from pathlib import Path
work = Path(os.environ["OP"])
base = Path.cwd() / "build"
if work.resolve() != work or work.parent != base or not work.name.startswith("mac-"):
    raise SystemExit("Unexpected workspace")
if any(p.is_mount() or p.is_symlink() for p in (work, *work.rglob("*"))):
    raise SystemExit("Unexpected mount or link")
shutil.rmtree(work)
PY
}
trap cleanup_workspace EXIT
app="$work/Zyl.app"
export SAMPLE="$work/Travel"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources/Languages" "$SAMPLE"/{Almaty,Photos,Routes}
python3 -B unix/mac_locales.py "$app/Contents/Resources"
cp unix/icons/Zyl.icns "$app/Contents/Resources/"
cp unix/icons/documents/*.icns "$app/Contents/Resources/"
python3 -B - <<'PY'
import io, os, plistlib, sys, zipfile
sys.path.insert(0, "unix")
from mac_locales import LOCALIZATIONS
from package import RELEASE
from pathlib import Path
sample = Path(os.environ['SAMPLE'])
with (sample.parent/'Zyl.app/Contents/Info.plist').open('wb') as f:
    plistlib.dump(dict(CFBundleDevelopmentRegion="en", CFBundleLocalizations=LOCALIZATIONS,
                       CFBundleShortVersionString=RELEASE, CFBundleIconFile="Zyl.icns",
                       CFBundleName="Zyl", CFBundleExecutable="ZylViewer",
                       CFBundleIdentifier="io.github.andqaz.Zyl.languages" if os.getenv("ZYL_TEST_LANGUAGES") else "io.github.andqaz.Zyl.preview",
                       CFBundlePackageType="APPL"), f)
with zipfile.ZipFile(sample/'Expedition.zip','w') as z:
    for name in ['Photos/Almaty.jpg','Photos/Lake.jpg','Routes/Trail.gpx','Map.pdf','Notes.txt','Budget.csv','Tracks.kml','Equipment.txt']:
        data = "Day,Route,Distance (km)\n1,Almaty,12\n2,Medeu,8\n3,Shymbulak,15\n4,Big Almaty Lake,24\n5,Charyn Canyon,17\n6,Kolsai Lakes,19\n" if name == "Budget.csv" else name * 128
        z.writestr(name, data)
        (sample/name).write_text(data)

(sample / "Travel.ini").write_bytes("[Travel]\nГород=Алматы\nМаршрут=Большое Алматинское озеро\nОписание=Путешествие по Казахстану".encode("cp1251"))
inner = (sample / "Expedition.zip").read_bytes()
for name in ["Fourth.zip", "Third.zip", "Second.zip", "Travel/Алматы.zip"]:
    output = io.BytesIO()
    with zipfile.ZipFile(output, "w") as z:
        z.writestr(name, inner)
        z.writestr("Itinerary.txt", "Almaty • Kolsai • Charyn")
        z.writestr("Expenses.csv", "Location,Cost")
        z.writestr("Routes/Lake.gpx", "Trail")
    inner = output.getvalue()
(sample.parent / "Journey.zip").write_bytes(inner)

PY
(cd "$SAMPLE" && zip -q -P sample ../Protected.zip Notes.txt)
cpu="$(uname -m)"
if [[ -n "${ZYL_TEST_APP:-}" ]]; then
    binaries="$ZYL_TEST_APP/Contents/MacOS"
    cpu="$(lipo -archs "$binaries/ZylViewer")"
    cp "$binaries/zyl" "$binaries/7zz" "$app/Contents/MacOS/"
else
    CGO_ENABLED=0 go build -o "$app/Contents/MacOS/zyl" ./cmd/zyl
fi
clang -arch "$cpu" -O1 -fobjc-arc -mmacosx-version-min=13 -framework AppKit -framework Quartz -framework ScreenCaptureKit -framework UniformTypeIdentifiers unix/tests/mac_workspace.m unix/task.c unix/queue.c unix/editor.c -o "$app/Contents/MacOS/ZylViewer"
codesign --force --sign - "$app/Contents/MacOS/zyl"
codesign --force --sign - "$app"
if [[ "${ZYL_TEST_FILES:-0}" == 1 ]]; then
    mkdir -p "$work/input/Folder/Empty" "$work/input/Folder/Sub" "$work/input/Dest"
    echo abc >"$work/input/Alpha.txt"
    echo xyz >"$work/input/Folder/Sub/Фото.txt"
    for fmt in zip 7z; do
        file="$work/Test.$fmt"
        "$app/Contents/MacOS/zyl" pack "$work/input" "$file"
        THEME="$fmt" CHECK_FILES=1 CHECK_DOCUMENT="$file" "$app/Contents/MacOS/ZylViewer" -OpenInstead YES -AppleLanguages '(ru)'
        "$app/Contents/MacOS/7zz" x -o"$work/$fmt" "$file" >/dev/null
        diff -r "$work/input/Folder" "$work/$fmt/Dest/Folder"
        diff -r "$work/input/Folder" "$work/$fmt/Dest/Folder (2)"
        diff -r "$work/input/Folder" "$work/$fmt/New/Folder"
        cmp "$work/input/Alpha.txt" "$work/$fmt/New/Alpha.txt"
        cmp "$work/input/Alpha.txt" "$work/$fmt/Dest/Alpha.txt"
        test -f "$work/$fmt/New/Note.txt"
        test ! -e "$work/$fmt/New/Renamed.txt"
        test ! -e "$work/$fmt/New/Note (2).txt"
        test ! -e "$work/$fmt/Folder"
        test ! -e "$work/$fmt/Alpha.txt"
        echo "PASS archive edits $fmt"
    done
    mkdir "$work/Extracted"
    cp "$work/Test.7z" "$SAMPLE/Travel.7z"
    CHECK_DISK_COMMANDS=1 THEME=light "$app/Contents/MacOS/ZylViewer" -OpenInstead NO -ZYL_ROOT UseArchiveName -AppleLanguages '(ru)'
    cmp "$SAMPLE/Budget.csv" "$work/Extracted/Expedition/Budget.csv"
    cmp "$work/input/Alpha.txt" "$work/Extracted/Travel/Dest/Alpha.txt"
    exit 0
fi
if [[ "${ZYL_TEST_DROP:-0}" == 1 ]]; then
    python3 -B - <<'PY'
import os, zipfile
from pathlib import Path
with zipfile.ZipFile(Path(os.environ["OP"]) / "Links.zip", "w") as archive:
    archive.writestr("first.txt", "first")
    archive.writestr("second.txt", "second")
    entry = zipfile.ZipInfo("Applications")
    entry.external_attr = 0o120777 << 16
    archive.writestr(entry, "/Applications")
PY
    for answer in cancel skip; do
        CHECK_LINKS="$answer" CHECK_DOCUMENT="$work/Links.zip" THEME=dark "$app/Contents/MacOS/ZylViewer" -OpenInstead NO -AppleLanguages '(ru)'
        if [[ "$answer" == cancel ]]; then
            test ! -e "$work/Links"
        else
            test ! -L "$work/Links/Applications" && test ! -e "$work/Links/Applications"
            test "$(cat "$work/Links/first.txt")" = first
            test "$(cat "$work/Links/second.txt")" = second
        fi
    done
    mkdir -p "$SAMPLE/Other/Empty" "$SAMPLE/Other/Вложенная" "$work/seed"
    echo test >"$SAMPLE/Other/Вложенная/写真.txt"
    echo original >"$work/seed/keep.txt"
    for format in zip 7z; do
        archive="$work/Drop.$format"
        export DEST="$work/output-$format"
        mkdir "$DEST"
        "$app/Contents/MacOS/zyl" pack "$work/seed" "$archive"
        CHECK_DROP=1 CHECK_DOCUMENT="$archive" THEME=dark "$app/Contents/MacOS/ZylViewer" -OpenInstead YES
        for name in Notes.txt Budget.csv Map.pdf Photos Routes Almaty Travel.ini Expedition.zip Other; do
            diff -r "$SAMPLE/$name" "$DEST/$name"
        done
        "$app/Contents/MacOS/7zz" t "$archive" >/dev/null
        echo "PASS $format import, export and verification"
    done
    exit 0
fi
if [[ "${ZYL_TEST_ENDURANCE:-0}" == 1 ]]; then
    CHECK_ENDURANCE=1 THEME=dark "$app/Contents/MacOS/ZylViewer" -AppleLanguages '(ru)'
    exit 0
fi
if [[ "${ZYL_TEST_LIFECYCLE:-0}" == 1 ]]; then
    export THEME=dark
    viewer="$app/Contents/MacOS/ZylViewer"
    for i in {1..5}; do
        CHECK_LIFECYCLE=close "$viewer"
    done
    src="$SAMPLE/Expedition.zip"
    CHECK_LIFECYCLE=view CHECK_DOCUMENT="$src" "$viewer" -OpenInstead YES
    CHECK_LIFECYCLE=quick CHECK_DOCUMENT="$src" "$viewer" -OpenInstead NO -ZYL_ROOT UseArchiveName
    cmp "$SAMPLE/Budget.csv" "$SAMPLE/Expedition/Budget.csv"
    for ext in zip 7z; do
        (cd "$SAMPLE" && "$app/Contents/MacOS/7zz" a "-t$ext" -mx=0 -v512b "$work/Series-$ext.$ext" Equipment.txt Notes.txt >/dev/null)
        CHECK_LIFECYCLE=quick CHECK_DOCUMENT="$work/Series-$ext.$ext.002" "$viewer" -OpenInstead NO -ZYL_ROOT UseArchiveName
        cmp "$SAMPLE/Equipment.txt" "$work/Series-$ext/Equipment.txt"
        CHECK_LIFECYCLE=volume CHECK_DOCUMENT="$work/Series-$ext.$ext.002" "$viewer" -OpenInstead YES
        echo "PASS Finder activation and encoding control for $ext.002"
    done
    CHECK_LIFECYCLE=conflict CHECK_DOCUMENT="$src" "$viewer" -OpenInstead NO -ZYL_ROOT UseArchiveName -ZYL_CONFLICT ConflictAsk
    CHECK_LIFECYCLE=password CHECK_DOCUMENT="$work/Protected.zip" "$viewer" -OpenInstead NO
    CHECK_LIFECYCLE=retry CHECK_DOCUMENT="$work/Protected.zip" "$viewer" -OpenInstead NO -ZYL_ROOT UseArchiveName
    cmp "$SAMPLE/Notes.txt" "$work/Protected/Notes.txt"
    mkdir "$work/locked"
    cp "$src" "$work/locked/Archive.zip"
    chmod 555 "$work/locked"
    CHECK_LIFECYCLE=denied CHECK_DOCUMENT="$work/locked/Archive.zip" "$viewer" -OpenInstead NO
    chmod 755 "$work/locked"
    python3 -B - <<'PY'
import os, zipfile
from pathlib import Path
broken = Path(os.environ["OP"]) / "Broken.zip"
with zipfile.ZipFile(broken, "w") as z:
    z.writestr("Original.txt", "OK")
broken.write_bytes(broken.read_bytes()[:-22])
PY
    CHECK_LIFECYCLE=repair CHECK_DOCUMENT="$work/Broken.zip" "$viewer" -OpenInstead YES -AppleLanguages '(ru)'
    test "$(unzip -p "$work/Recovered.zip" Original.txt)" = OK
    echo "PASS close, view, quick extraction and prompts"
    exit 0
fi
if [[ "${ZYL_TEST_LARGE:-0}" == 1 ]]; then
    python3 -B - <<'PY'
import os, zipfile
from pathlib import Path
with zipfile.ZipFile(Path(os.environ["OP"]) / "Reports.zip", "w") as archive:
    for index in range(100000):
        archive.writestr(f"Region-{index // 1000:02d}/report-{index:05d}.csv", f"{index},Almaty")
PY
    CHECK_LARGE=1 THEME=dark "$app/Contents/MacOS/ZylViewer" -AppleLanguages '(ru)'
    exit 0
fi
if [[ "${ZYL_TEST_MENU:-0}" == 1 ]]; then
    for theme in light dark; do
        CHECK_MENU=1 THEME="$theme" "$app/Contents/MacOS/ZylViewer" -AppleLanguages '(ru)'
    done
    exit 0
fi
if [[ "${ZYL_TEST_LANGUAGES:-0}" == 1 ]]; then
    for locale in de ja fr zh es pt it ko kk ru en; do
        THEME="$locale" CHECK_LOCALE="$locale" CHECK_SETTINGS=1 "$app/Contents/MacOS/ZylViewer" -AppleLanguages "($locale)"
        THEME="$locale" CHECK_RESTART="$locale" "$app/Contents/MacOS/ZylViewer" -AppleLanguages '(nl-NL, fr-FR)'
    done
    exit 0
fi
for theme in light dark; do
    THEME="$theme" "$app/Contents/MacOS/ZylViewer" -AppleLanguages '(ru)'
    CHECK_NESTED=1 THEME="$theme" "$app/Contents/MacOS/ZylViewer" -AppleLanguages '(ru)'
done

# Расширенный прогон с реальным сжатием, паузой, отменой и сверкой SHA-256.
if [[ "${ZYL_TEST_OPERATIONS:-0}" == 1 ]]; then
    python3 -B - <<'PY'
import os, zipfile
from pathlib import Path
root = Path(os.environ["OP"])
source = root / "Film"
source.mkdir()
with zipfile.ZipFile(root / "Expedition.zip", "w", zipfile.ZIP_DEFLATED, compresslevel=1) as archive:
    for n in range(4096):
        file = source / f"Frame-{n:04d}.bin"
        file.write_bytes(os.urandom(65536) * 2)
        archive.write(file, file.name)
PY
    CHECK_OPERATIONS=1 THEME=dark "$app/Contents/MacOS/ZylViewer" -AppleLanguages '(ru)'
    CHECK_OPERATIONS=1 EXPECT_HISTORY=1 CHECK_HISTORY_LIMIT=1 THEME=light "$app/Contents/MacOS/ZylViewer" -AppleLanguages '(ru)'
    python3 -B - <<'PY'
import os, zipfile
from pathlib import Path
from hashlib import sha256
root = Path(os.environ["OP"])
def digests(folder):
    return {p.name: sha256(p.read_bytes()).digest() for p in folder.iterdir()}
expected = digests(root / "Film")
runs = list(root.glob("*/Almaty.zip"))
if len(runs) != 2 or len(expected) != 4096:
    raise SystemExit("Incomplete operation runs")
for path in runs:
    with zipfile.ZipFile(path) as z:
        if len(z.namelist()) != len(expected) or {n:sha256(z.read(n)).digest() for n in z.namelist()} != expected:
            raise SystemExit("ZIP mismatch")
    if digests(path.parent / "Expedition") != expected or (path.parent / "Cancelled.zip").exists():
        raise SystemExit("Extraction or cancellation mismatch")
print("PASS SHA-256, 4096 files per run")
PY
    for theme in light dark; do
        CHECK_FEATURES=1 THEME="$theme" "$app/Contents/MacOS/ZylViewer" -AppleLanguages '(ru)'
    done
fi
