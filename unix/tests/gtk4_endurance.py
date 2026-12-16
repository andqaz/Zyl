"""Стресс-тест очереди GTK с теми же форматами и размерами данных, что в AppKit.

В одном процессе выполняет группы операций, сверяет все файлы и журналирует
память и дескрипторы интерфейса после каждой группы. Запускается из wayland.sh.
"""

import hashlib
import os
import resource
import sys
import time
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(sys.argv[1]).resolve() / "desktop"))
from app import Application
from common import GLib, options
from workspace import Workspace

root = Path(os.environ["work"]).resolve()
assert root.parent == Path("build").resolve() and root.name.startswith("wayland-")
rounds = int(os.environ["ZYL_ENDURANCE_ROUNDS"])
assert 1 <= rounds <= 50
formats = ("zip", "7z", "tar", "tar.gz", "tar.zst")
original = root / "Original"
original.mkdir()
for name in ("Документ.txt", "Құжат.bin", "写真.csv"):
    (original / name).write_bytes(os.urandom(65536))


def hashes(folder):
    """Вычисляет SHA-256 для каждого из трёх файлов набора."""
    return {
        p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in folder.iterdir()
    }


def sample(index):
    """Записывает RSS и число открытых дескрипторов основного процесса."""
    rss = int(Path("/proc/self/statm").read_text().split()[1]) * os.sysconf(
        "SC_PAGE_SIZE"
    )
    print(
        "IDLE",
        index,
        "rss",
        rss,
        "fds",
        len(list(Path("/proc/self/fd").iterdir())),
        flush=True,
    )


expected = hashes(original)
print("DATA", expected, flush=True)
options.update(ZYL_AUTO_UPDATE="Disabled", ZYL_ROOT="UseArchiveName")
app = Application()
assert app.register(None)
app.workspace = win = Workspace(app)
win.present()
win.navigate(original)
center = app.center
context = GLib.MainContext.default()


def pump(condition):
    """Прерывает прогон, если окно перестало обслуживать очередь."""
    until = time.monotonic() + 30
    while not condition():
        if time.monotonic() > until:
            raise TimeoutError(condition.__code__.co_firstlineno)
        if not context.iteration(False):
            time.sleep(0.001)


pump(lambda: not win.loading)
sample(0)
total = 0

for i in range(1, rounds + 1):
    archives = [root / f"run-{i}.{ext}" for ext in formats]
    outputs = [root / f"out-{i}-{k}" for k in range(len(formats))]
    for mode, paths in (
        ("pack", zip([original] * len(formats), archives)),
        ("extract", zip(archives, outputs)),
    ):
        t = time.monotonic()
        jobs = [
            center.start(
                "Compression" if mode == "pack" else "Extracting", mode, src, dst
            )
            for src, dst in paths
        ]
        assert len(center.running) == 2 and len(center.waiting) == 3
        if i == 1 and mode == "pack":
            skipped = root / "Skipped.zip"
            extra = center.start("Compression", "pack", original, skipped)
            assert extra in center.waiting
            center.cancel(extra)
            assert (
                extra.finished
                and extra.cancelled
                and extra.proc is None
                and not skipped.exists()
            )
            center.clear_done()
            assert len(center.active()) == 5
            print("PASS cancel queued task and preserve five active tasks")
        pump(lambda: not center.active())
        assert not center.running and not center.waiting
        total += time.monotonic() - t
        assert not center.timer and len(center.jobs) <= 25
        assert all(
            j.finished and j.proc.poll() == 0 and not j.error and not j.cancelled
            for j in jobs
        ), [j.error for j in jobs]
    for path in outputs:
        assert hashes(path) == expected
    sample(i)
center.clear_done()
assert not center.jobs
print(
    "PASS endurance",
    rounds * len(formats),
    "archives and extractions",
    rounds * len(formats) * len(expected),
    "files",
    round(total, 3),
    "s",
    "peak KiB",
    resource.getrusage(resource.RUSAGE_SELF).ru_maxrss,
)

# Повторяем профиль AppKit с большим каталогом после непрерывной работы очереди.
big = root / "Reports.zip"
with zipfile.ZipFile(big, "w") as archive:
    for index in range(100000):
        archive.writestr(
            f"Region-{index // 1000:02d}/report-{index:05d}.csv", f"{index},Almaty"
        )
t = time.monotonic()
win.navigate(big)
pump(lambda: win.archive == big and len(win.table.entries) == 100)
print("100k open", time.monotonic() - t)
win.find()
win.whole.set_active(True)
win.search.set_text("*.csv")
win.render()
t = time.monotonic()
win.search.set_text("*/report-003??.csv")
win.render()
pump(
    lambda: (
        len(win.table.entries) == 100
        and win.table.entries[0].name.endswith("00300.csv")
    )
)
print("100k search", time.monotonic() - t)
win.table.selection.select_item(0, True)
win.locate_result()
pump(lambda: win.prefix == "Region-00/" and win.table.selected())
assert win.table.selected()[0].path == "Region-00/report-00300.csv"
print("PASS large catalog, mask cancellation and locate")
win.close()
pump(lambda: app.workspace is None)
app.storage.cleanup()
