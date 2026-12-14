#!/usr/bin/env bash
# Проверяет открытие документов через Launch Services после установки из DMG.
# Сверяет извлечённые данные, включая каталог со сложным именем и том только для чтения.
set -euo pipefail
app="$1"
work="$2/Finder"
mkdir -p "$work/in" "$work/readonly" "$work/mount"
printf 'Finder test' > "$work/in/Отчёт №1.txt"
for format in zip 7z; do
    archive="$work/Мои документы ($format).$format"
    (cd "$work/in" && "$app/Contents/MacOS/7zz" a "-t$format" "$archive" . >/dev/null)
    open -W -n -a "$app" "$archive"
    cmp "$work/in/Отчёт №1.txt" "$work/Отчёт №1.txt"
    mv "$work/Отчёт №1.txt" "$work/verified-$format.txt"
done
# Проверяем исходный пользовательский сценарий на закреплённом публичном выпуске.
curl -fsSL --retry 3 https://github.com/noah-nuebling/mac-mouse-fix/releases/download/3.1.0/MacMouseFixApp.zip -o "$work/MacMouseFixApp.zip"
(cd "$work" && echo 'afee98a91e86b287cc28c652fddefeeb02e17573af0e666d1ffa542f1025308f  MacMouseFixApp.zip' | shasum -a 256 -c -)
open -W -n -a "$app" "$work/MacMouseFixApp.zip"
framework="$work/Mac Mouse Fix.app/Contents/Frameworks/Sparkle.framework"
[[ "$(readlink "$framework/Resources")" == Versions/Current/Resources ]]
[[ -d "$framework/Resources" && -x "$framework/Sparkle" ]]
codesign --verify --deep --strict "$work/Mac Mouse Fix.app"
# В CI приложение помещено в изолированный каталог вне /Applications.
register=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
"$register" -f "$app"
/System/Library/CoreServices/pbs -update
clang -fobjc-arc -framework AppKit unix/tests/mac_services.m -o "$work/service-test"
open --stderr "$work/provider.log" -a "$app"
sleep 1
cp "$work/Мои документы (zip).zip" "$work/service.zip"
for i in {1..15}; do
    if "$work/service-test" "$work/service.zip" "Extract with Zyl" "$work/Отчёт №1.txt"; then break; fi
    sleep 1
done
for i in {1..100}; do
    [[ -f "$work/Отчёт №1.txt" ]] && break
    sleep .1
done
if [[ ! -f "$work/Отчёт №1.txt" ]]; then
    cat "$work/provider.log"
    ls -la "$work"
    /System/Library/CoreServices/pbs -dump_pboard | grep -i -C5 zyl || true
    exit 1
fi
cmp "$work/in/Отчёт №1.txt" "$work/Отчёт №1.txt"
mkdir -p "$work/Selection/Folder"
printf 'one' > "$work/Selection/a.txt"
printf 'two' > "$work/Selection/Folder/b.txt"
touch "$work/Selection/skip.txt"
"$work/service-test" "$work/Selection/a.txt" "Compress with Zyl" "$work/Selection/Selection.zip" "$work/Selection/Folder"
[[ "$(unzip -p "$work/Selection/Selection.zip" Folder/b.txt)" == two ]]
[[ "$(unzip -p "$work/Selection/Selection.zip" a.txt)" == one ]]
if unzip -Z1 "$work/Selection/Selection.zip" | grep -Fxq skip.txt; then exit 1; fi
project="$work/one.posobie.kz"
bin=node_modules/.bin/autoprefixer
target=../autoprefixer/bin/autoprefixer
mkdir -p "$project/node_modules/.bin" "$project/node_modules/autoprefixer/bin" "$work/roundtrip"
printf 'npm fixture' > "$project/node_modules/autoprefixer/bin/autoprefixer"
chmod 755 "$project/node_modules/autoprefixer/bin/autoprefixer"
ln -s "$target" "$project/$bin"
"$work/service-test" "$project" "Compress with Zyl" "$project.zip"
mv "$project.zip" "$work/roundtrip/project.zip"
open -W -n -a "$app" "$work/roundtrip/project.zip"
restored="$work/roundtrip/node_modules/.bin/autoprefixer"
[[ -L "$restored" ]] || restored="$work/roundtrip/project/$bin"
[[ "$(readlink "$restored")" == "$target" && -x "$restored" ]]
cmp "$project/$bin" "$restored"
cp "$work/Мои документы (zip).zip" "$work/readonly/check.zip"
hdiutil create -fs HFS+ -format UDZO -volname ZylFixture -srcfolder "$work/readonly" "$work/readonly.dmg"
hdiutil attach -readonly -nobrowse -mountpoint "$work/mount" "$work/readonly.dmg"
trap 'hdiutil detach "$work/mount"' EXIT
if printf '\n' | "$app/Contents/MacOS/zyl" desktop-job extract "$work/mount/check.zip" "$work/mount/check" 2>"$work/error"; then exit 1; fi
grep -F 'ZYL_DESTINATION_DENIED' "$work/error"
