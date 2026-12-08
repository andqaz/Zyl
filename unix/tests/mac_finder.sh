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
    cmp "$work/in/Отчёт №1.txt" "${archive%.*}/Отчёт №1.txt"
done
# В CI приложение помещено в изолированный каталог вне /Applications.
register=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
"$register" -f "$app"
/System/Library/CoreServices/pbs -update
clang -fobjc-arc -framework AppKit unix/tests/mac_services.m -o "$work/service-test"
cp "$work/Мои документы (zip).zip" "$work/service.zip"
for i in {1..15}; do
    if "$work/service-test" "$work/service.zip"; then break; fi
    sleep 1
done
for i in {1..100}; do
    [[ -f "$work/service/Отчёт №1.txt" ]] && break
    sleep .1
done
cmp "$work/in/Отчёт №1.txt" "$work/service/Отчёт №1.txt"
cp "$work/Мои документы (zip).zip" "$work/readonly/check.zip"
hdiutil create -fs HFS+ -format UDZO -volname ZylFixture -srcfolder "$work/readonly" "$work/readonly.dmg"
hdiutil attach -readonly -nobrowse -mountpoint "$work/mount" "$work/readonly.dmg"
trap 'hdiutil detach "$work/mount"' EXIT
if printf '\n' | "$app/Contents/MacOS/zyl" desktop-job extract "$work/mount/check.zip" "$work/mount/check" 2>"$work/error"; then exit 1; fi
grep -F 'ZYL_DESTINATION_DENIED' "$work/error"
