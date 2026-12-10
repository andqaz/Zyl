#!/usr/bin/env bash
# Проверяет установку обновления в изолированную копию приложения на runner macOS.
set -euo pipefail
original="$1"
work="$2/update-test"
mkdir -p "$work/new"
cp -R "$original" "$work/Zyl.app"
cp -R "$original" "$work/new/Zyl.app"
plist="$work/new/Zyl.app/Contents/Info.plist"
/usr/libexec/PlistBuddy -c 'Set :CFBundleShortVersionString 1.2.8' "$plist"
codesign --force --sign - "$work/new/Zyl.app"
# Disk Arbitration на runner иногда ещё освобождает предыдущий том.
for attempt in 1 2 3; do
    if hdiutil create -ov -fs HFS+ -format UDZO -volname Zyl -srcfolder "$work/new" "$work/new.dmg"; then break; fi
    if [[ "$attempt" == 3 ]]; then exit 1; fi
    sleep 2
done
hash=$(shasum -a 256 "$work/new.dmg" | awk '{print $1}')
core="$original/Contents/MacOS/zyl"
if "$core" desktop-job install-mac "$work/new.dmg" "$work/Zyl.app" v1.2.8 sha256:invalid; then exit 1; fi
[[ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$work/Zyl.app/Contents/Info.plist")" == 1.2.7 ]]
"$core" desktop-job install-mac "$work/new.dmg" "$work/Zyl.app" v1.2.8 "sha256:$hash"
[[ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$work/Zyl.app/Contents/Info.plist")" == 1.2.8 ]]
codesign --verify --deep --strict "$work/Zyl.app"
