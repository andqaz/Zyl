#!/bin/sh
# Обновляет индекс значков Ubuntu при установке и удалении DEB.
# В отличие от hicolor, Yaru не регистрирует собственный триггер dpkg.
set -e
case "$1" in
    configure|remove|disappear)
        if [ -f /usr/share/icons/Yaru/index.theme ] && command -v gtk-update-icon-cache >/dev/null; then
            gtk-update-icon-cache -q -f /usr/share/icons/Yaru
        fi
        ;;
esac
