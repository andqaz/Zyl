"""Проверяет обмен файлами между двумя независимыми приложениями в Wayland.

Использует установленный Nautilus, реальные виджеты Zyl и виртуальный ввод
Mutter. Данные и дисплей изолированы сценарием wayland.sh.
"""

import hashlib
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

package = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(package / "desktop"))
from app import Application
from common import GLib, options
from wayland_input import WaylandPointer
from workspace import Workspace

root = Path(os.environ["work"])
report = Path("build/wayland-drop")
exchange = root / "Travel"
exchange.mkdir()
options.update(ZYL_AUTO_UPDATE="Disabled", ZYL_LANGUAGE="ru")
app = Application()
assert app.register(None)
app.workspace = win = Workspace(app)
ctx = GLib.MainContext.default()


def wait(condition, timeout=10):
    """Ожидает сигнала интерфейса или изменения содержимого на диске."""
    end = time.monotonic() + timeout
    while not condition():
        if time.monotonic() > end:
            raise TimeoutError(condition.__code__.co_firstlineno)
        if not ctx.iteration(False):
            time.sleep(0.002)


def rest(sec):
    """Обрабатывает кадры анимаций GTK и оконного менеджера."""
    end = time.monotonic() + sec
    wait(lambda: time.monotonic() >= end)


def key(*codes):
    """Отправляет сочетание клавиш только приватному дисплею."""
    for pressed, seq in ((True, codes), (False, reversed(codes))):
        for code in seq:
            mouse._call("NotifyKeyboardKeycode", GLib.Variant("(ub)", (code, pressed)))
            rest(0.045)


def shot(name):
    """Сохраняет кадр двух окон только из созданного тестом сеанса."""
    pictures = root / "Pictures"
    before = set(pictures.rglob("*.png"))
    key(42, 99)
    rest(0.6)
    (file,) = set(pictures.rglob("*.png")) - before
    shutil.copyfile(file, report / f"{name}.png")


def point(x, y):
    """Позиционирует мышь на виртуальном мониторе 1600 × 1000."""
    mouse._move(4000, 4000)
    rest(0.1)
    mouse._move(x - 1599, y - 999)
    rest(0.14)
    if x < 800:
        dx, dy = win.get_surface_transform()
        mouse.move(x + dx, y - 32 + dy)


def drag(x, y, tx, ty):
    """Перемещает мышь с нажатой кнопкой через границу окон."""
    point(x, y)
    mouse._call("NotifyPointerButton", GLib.Variant("(ib)", (272, True)))
    rest(0.1)
    mouse._move(14, 0)
    rest(0.1)
    for _ in range(16):
        mouse._move((tx - x - 14) / 16, (ty - y) / 16)
        rest(0.03)
    rest(0.32)
    mouse._call("NotifyPointerButton", GLib.Variant("(ib)", (272, False)))
    rest(0.45)


def snapshot(folder):
    """Включает в сверку пустые папки и контрольные суммы каждого файла."""
    return {
        p.relative_to(folder).as_posix(): None
        if p.is_dir()
        else hashlib.sha256(p.read_bytes()).hexdigest()
        for p in folder.rglob("*")
    }


def run_case(ext, kind):
    """Извлекает данные в Nautilus и переносит их обратно в другой архив."""
    case = root / f"{kind}-{ext}"
    original = case / "input"
    original.mkdir(parents=True)
    if kind != "folder":
        (original / "Notes 01.txt").write_text("Almaty")
    if kind != "file":
        sub = original / "Photos"
        (sub / "Empty").mkdir(parents=True)
        (sub / "Озеро.jpg").write_bytes(os.urandom(65536))
        (sub / "写真.txt").write_text("Көлсай")
    if kind == "mixed":
        (original / "План.csv").write_text("Medeu,15")
        (original / "Routes").mkdir()
        (original / "Routes" / "Day 1.txt").write_text("Маршрут")
    expected = snapshot(original)
    src = case / ("Almaty." + ext)
    dest = case / ("Journey." + ext)
    seven = str(package / "7zz")
    (case / "Keep.txt").write_text("Original")
    for path, folder, name in [(src, original, "."), (dest, case, "Keep.txt")]:
        subprocess.run(
            [seven, "a", str(path), name],
            cwd=folder,
            check=True,
            stdout=subprocess.DEVNULL,
        )
    win.navigate(src)
    wait(lambda: win.archive == src and not win.loading)
    rest(0.2)
    if kind == "mixed":
        point(75, 178)
        mouse.click()
        rest(0.18)
        key(29, 30)
        wait(lambda: len(win.table.selected()) == 4)
    cache = Path(GLib.get_user_cache_dir()) / "zyl/drag"
    before = set(cache.glob("drag-*"))
    drag(75, 178, 1160, 408)
    wait(lambda: snapshot(exchange) == expected, 4)
    copies = len(set(cache.glob("drag-*")) - before)
    assert copies == 1, (ext, kind, copies)
    print("PASS export", ext, kind, "copies", copies, flush=True)
    if kind == "mixed" and ext == "zip":
        shot("to-nautilus")
    win.navigate(dest)
    wait(lambda: win.archive == dest and not win.loading)
    rest(0.25)
    if kind == "mixed":
        point(1082, 146)
        mouse.click()
        rest(0.2)
        key(29, 30)
        rest(0.2)
    drag(1082, 146, 400, 450)
    wait(
        lambda: (
            not win.saving
            and not win.loading
            and len(win.table.entries) == len(list(original.iterdir())) + 1
        ),
        5,
    )
    rest(0.25)
    out = case / "verify"
    subprocess.run(
        [seven, "x", str(dest), "-o" + str(out)], check=True, stdout=subprocess.DEVNULL
    )
    assert snapshot(out) == {
        **expected,
        "Keep.txt": hashlib.sha256(b"Original").hexdigest(),
    }
    assert snapshot(exchange) == expected
    if kind == "mixed" and ext == "zip":
        shot("to-zyl")
    print("PASS import", ext, kind, "SHA-256", flush=True)
    for p in exchange.iterdir():
        p.rename(case / p.name)
    rest(0.24)


win.present()
win.navigate(exchange)
wait(lambda: not win.loading and win.directory == exchange)
mouse = WaylandPointer(win, wait)
key(42)
wait(win.is_active)
key(125, 105)
rest(0.7)
print(
    "ZYL", win.get_width(), win.table.area.get_width(), type(win.get_display()).__name__
)
proc = subprocess.Popen(["nautilus", "--new-window", str(exchange)])
rest(2)
key(125, 106)
rest(0.7)
try:
    for ext in ("zip", "7z"):
        for kind in ("file", "folder", "mixed"):
            run_case(ext, kind)
except Exception:
    shot("failure")
    raise
finally:
    win.close()
    mouse.close()
    app.storage.cleanup()
