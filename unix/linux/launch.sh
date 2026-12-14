#!/bin/sh
# Стабильная точка входа DEB. Выбирает свежую копию текущего пользователя
# и удерживает её до выхода процесса. Системные вызовы root используют пакет ОС.
case "${0##*/}" in zyl-viewer) program=Zyl ;; *) program=zyl ;; esac
system=/usr/lib/zyl
if [ "$(id -u)" -eq 0 ]; then exec "$system/$program" "$@"; fi
cache=${XDG_CACHE_HOME:-$HOME/.cache}/zyl-updates
base=${XDG_DATA_HOME:-$HOME/.local/share}/zyl/versions
if mkdir -p -m 700 "$cache" && [ -w "$cache" ]; then
    exec 9>"$cache/activity"
    flock -s 9 || exit 1
    active=$(readlink "$base/current") || active=
    case "$active" in
        ''|*[!0-9.]*) ;;
        *) if dpkg --compare-versions "$active" gt '@VERSION@' && [ -x "$base/$active/$program" ]; then
               exec "$base/$active/$program" "$@"
           fi ;;
    esac
fi
exec "$system/$program" "$@"
