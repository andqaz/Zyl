#!/usr/bin/env bash
# Поднимает отдельный GNOME Shell без XWayland для тестов GTK и снимков справки.
# Собственная D-Bus сессия и временные каталоги изолируют пользовательский рабочий стол.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
app="$(realpath "${1:-/usr/lib/zyl}")"
test -x "$app/zyl"
work="$(mktemp -d "$PWD/build/wayland-XXXXXX")"
export work app
cleanup() {
    python3 -B - <<'PY'
import os
import shutil
import signal
import time
from pathlib import Path
root = Path(os.environ["work"])
if root.resolve() != root or root.parent != Path.cwd()/"build" or not root.name.startswith("wayland-"):
    raise SystemExit("Unexpected Wayland directory")
# GVfs в сеансе Nautilus иногда оставляет дочерний wsdd после закрытия
# шины. Учитываем только точный сокет временного сеанса и свой UID.
for entry in Path("/proc").glob("[0-9]*"):
    try:
        if entry.stat().st_uid != os.getuid():
            continue
        fd = os.pidfd_open(int(entry.name))
    except (FileNotFoundError, ProcessLookupError, PermissionError):
        continue
    try:
        argv = (entry / "cmdline").read_bytes().split(b"\0")
        socket = root / "runtime/gvfsd/wsdd"
        if argv == [b"python3", b"/usr/bin/wsdd", b"--no-host", b"--discovery",
                    b"--listen", os.fsencode(socket), b""]:
            signal.pidfd_send_signal(fd, signal.SIGTERM)
    except (FileNotFoundError, ProcessLookupError, PermissionError):
        continue
    finally:
        os.close(fd)
# После остановки D-Bus порталы ещё освобождают временные doc и gvfs.
for attempt in range(50):
    if not any((root / "runtime" / name).is_mount() for name in ("doc", "gvfs")):
        break
    time.sleep(.1)
stack = [root]
while stack:
    path = stack.pop()
    if path.is_mount() or path.is_symlink():
        raise SystemExit(f"Unexpected mount or link: {path}")
    if path.is_dir():
        stack.extend(path.iterdir())
shutil.rmtree(root)
PY
}
trap cleanup EXIT
export GDK_BACKEND=wayland GSK_RENDERER=cairo GSETTINGS_BACKEND=memory LIBGL_ALWAYS_SOFTWARE=1
unset DISPLAY
export TMPDIR="$work" XDG_RUNTIME_DIR="$work/runtime" XDG_CONFIG_HOME="$work/config"
export XDG_CACHE_HOME="$work/cache" XDG_DATA_HOME="$work/data" WAYLAND_DISPLAY=zyl-guide
mkdir -m 700 "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"
export HOME="$work" GSETTINGS_BACKEND=keyfile XDG_SESSION_TYPE=wayland
gsettings set org.gnome.desktop.interface enable-hot-corners false
gsettings set org.gnome.desktop.notifications show-banners false
if [[ "${ZYL_WAYLAND_DROP:-}" == 1 ]]; then
    mkdir -p "$work/Pictures" build/wayland-drop
    echo 'XDG_PICTURES_DIR="$HOME/Pictures"' >"$XDG_CONFIG_HOME/user-dirs.dirs"
    gsettings set org.gnome.nautilus.preferences default-folder-viewer list-view
    gsettings set org.gnome.mutter.keybindings toggle-tiled-left "['<Super>Left']"
    gsettings set org.gnome.mutter.keybindings toggle-tiled-right "['<Super>Right']"
fi
dbus-run-session -- bash -se <<'WL'
gnome-shell --wayland --no-x11 --headless --virtual-monitor 1600x1000 --wayland-display "$WAYLAND_DISPLAY" >"$work/shell.log" 2>&1 &
shell_pid=$!
trap 'kill "$shell_pid" 2>/dev/null || true; wait "$shell_pid" || true' EXIT
for i in {1..100}; do
    if grep -q 'GNOME Shell started' "$work/shell.log"; then break; fi
    sleep .1
done
test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" || { tail "$work/shell.log";exit 1; }
if [[ "${ZYL_WAYLAND_DROP:-}" == 1 ]]; then
    timeout 150s python3 -Bu unix/tests/wayland_drop.py "$app"
elif [[ -n "${ZYL_ENDURANCE_ROUNDS:-}" ]]; then
    timeout 240s python3 -Bu unix/tests/gtk4_endurance.py "$app"
elif [[ -n "${ZYL_GUIDE_LANGUAGES:-}" ]]; then
    mkdir -p build/gtk-guide
    for code in $ZYL_GUIDE_LANGUAGES; do
        python3 -B unix/tests/gtk4_guide.py "$app" "$code" build/gtk-guide
    done
else
    timeout 90s python3 -B unix/tests/gtk4_workspace.py "$app"
    echo 'PASS GTK test process exited normally'
fi
kill -0 "$shell_pid"
WL
