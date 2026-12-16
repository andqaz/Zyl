"""Снимает окна поставки Zyl через GTK на Wayland, без захвата рабочего стола.

Запускается по одному процессу на язык. Работает с временным проектом внутри
build и экспортирует только поверхности приложения, включая реальную задачу.
"""

import os
import sys
import tempfile
import time
import zipfile
from pathlib import Path

package, language, target = sys.argv[1:]
sys.path.insert(0, str(Path(package).resolve() / "desktop"))
work = tempfile.TemporaryDirectory(dir=Path("build").resolve())
root = Path(work.name)
os.environ.update(
    HOME=str(root),
    XDG_CONFIG_HOME=str(root / ".config"),
    XDG_CACHE_HOME=str(root / ".cache"),
    LANGUAGE=language,
    TMPDIR=str(root),
)
config = root / ".config"
config.mkdir()
with (config / "user-dirs.dirs").open("w") as f:
    for kind in ("DESKTOP", "DOWNLOAD", "DOCUMENTS", "MUSIC", "PICTURES", "VIDEOS"):
        folder = "Downloads" if kind == "DOWNLOAD" else kind.title()
        (root / folder).mkdir()
        f.write(f'XDG_{kind}_DIR="$HOME/{folder}"\n')
from app import Application
from common import LANGS, GLib, Gtk, options, theme
from dialogs import create_dialog, preferences
from workspace import Workspace

assert language in LANGS
options.update(
    ZYL_AUTO_UPDATE="Disabled",
    ZYL_LANGUAGE=language,
    ZYL_THEME="Dark",
    ZYL_FORMAT="zip",
    Startup=str(root / "Documents"),
)
theme()
app = Application()
assert app.register(None)
ctx = GLib.MainContext.default()


def wait(condition, timeout=10):
    """Ожидает состояний виджета или задачи, обрабатывая события GTK."""
    end = time.monotonic() + timeout
    while not condition():
        if time.monotonic() > end:
            raise TimeoutError(condition.__code__.co_firstlineno)
        ctx.iteration(False)
        time.sleep(0.002)


def capture(window, name):
    """Сохраняет один отрисованный кадр нативного окна в его фактическом размере."""
    wait(lambda: window.get_mapped() and window.get_width() > 10)
    end = time.monotonic() + 0.48
    wait(lambda: time.monotonic() > end)
    paint = Gtk.WidgetPaintable.new(window)
    snap = Gtk.Snapshot()
    paint.snapshot(snap, window.get_width(), window.get_height())
    node = snap.to_node()
    texture = window.get_renderer().render_texture(node, None)
    path = Path(target) / f"{language}-{name}.png"
    assert texture.save_to_png(str(path))
    print(path.name, texture.get_width(), texture.get_height(), flush=True)


def modal():
    """Находит открытое окно параметров или настроек."""
    return next(
        (w for w in Gtk.Window.list_toplevels() if w.get_visible() and w.get_modal()),
        None,
    )


def render():
    """Воспроизводит настоящий проект и делает снимки пяти состояний Zyl."""
    folder = root / "Documents" / "Almaty"
    folder.mkdir()
    files = {
        "Photos/Lake.txt": "Kolsai",
        "Maps/Points.csv": "43.23,76.91",
        "Documents/Plan.txt": "Almaty",
        "Routes/Day-1.csv": "Almaty, Medeu",
        "Routes/Day-2.csv": "Medeu, Shymbulak",
        "Budget.csv": "Date, KZT",
        "Expedition.txt": "Almaty\n\n01  Medeu\n02  Shymbulak\n03  Kolsai\n04  Charyn",
        "Notes.md": "# Expedition",
        "Schedule.csv": "Almaty, 08:00",
        "Tracks.kml": "<kml/>",
    }
    archive = folder / "Expedition.zip"
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            z.writestr(name, data)
    app.workspace = win = Workspace(app)
    win.present()
    assert type(win.get_display()).__name__ == "GdkWaylandDisplay"
    win.navigate(archive)
    wait(lambda: win.archive == archive and len(win.table.entries) == 9)
    capture(win, "archive")
    index = next(
        i for i, e in enumerate(win.table.entries) if e.name == "Expedition.txt"
    )
    win.table.selection.select_item(index, True)
    win.inspector.peek.set_active(True)
    wait(lambda: not win.inspector.job)
    capture(win, "preview")
    win.navigate(folder)
    wait(lambda: not win.loading and not win.archive)
    create_dialog(win, [archive])
    wait(modal)
    capture(modal(), "create")
    modal().close()
    wait(lambda: not modal())
    preferences(win)
    wait(modal)
    capture(modal(), "settings")
    modal().close()
    wait(lambda: not modal())
    source = root / "Photos.bin"
    source.write_bytes(os.urandom(32 * 1024 * 1024))
    jobs = []
    for name in ("Photos.zip", "Almaty.zip"):
        jobs.append(
            app.center.start(
                "Compression",
                "pack",
                source,
                root / name,
                settings={"ZYL_LEVEL": "9", "ZYL_PACK_THREADS": "1"},
            )
        )
    try:
        for job in jobs:
            wait(lambda job=job: job.percent >= 15 or job.finished)
            job.send("PAUSE")
            wait(lambda job=job: job.paused or job.finished)
            assert not job.finished
        app.center.popup.popdown()
        app.center.show()
        capture(app.center.panel, "floating")
    finally:
        for job in jobs:
            job.cancel()
        wait(lambda: all(j.finished for j in jobs))
    win.close()
    wait(lambda: app.workspace is None)


try:
    render()
finally:
    app.storage.cleanup()
    work.cleanup()
