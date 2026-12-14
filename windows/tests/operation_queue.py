"""Проверка очереди Windows через настоящие окна Zyl.Progress.

Ограничивает процессоры только у тестового дерева, проверяет остановку ядра,
отмену и содержимое ZIP после возобновления упаковки и распаковки.
"""
import ctypes
import hashlib
import random
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

import psutil
from viewer_controls import enum, send, u, wait

PAUSE, STATUS, BAR = 118, 115, 113
WM_COMMAND, WM_CLOSE, PBM_GETPOS = 273, 16, 0x408


def _label(handle):
    buf = ctypes.create_unicode_buffer(256)
    send(handle, 13, len(buf), ctypes.addressof(buf))
    return buf.value


class _Task:
    """Владеет процессом и его диалогом до окончания сценария."""

    def __init__(self, app, mode, source, dest, tasks):
        self.proc = psutil.Popen([app / "Zyl.Progress.exe", mode, source, dest], stdout=subprocess.PIPE)
        tasks.append(self)
        self.window = wait(lambda: next((w for w in enum(self.proc.pid) if u.GetDlgItem(w, BAR)), None), mode)
        self.button = u.GetDlgItem(self.window, PAUSE)

    def running(self):
        def ready():
            if self.proc.poll() is not None:
                raise RuntimeError("Операция завершилась до проверки паузы")
            return u.IsWindowEnabled(self.button) and self.proc.children()

        wait(ready, "запуск ядра")

    def queued(self):
        time.sleep(0.24)
        assert not self.proc.children() and not u.IsWindowEnabled(self.button)
        assert _label(u.GetDlgItem(self.window, STATUS)) in {"В очереди…", "Waiting in queue…", "Кезекте…"}

    def pause(self):
        self.running()
        original = _label(self.button)
        send(self.window, WM_COMMAND, PAUSE, 0)
        assert _label(self.button) != original
        child = self.proc.children()[0]
        bar = u.GetDlgItem(self.window, BAR)
        time.sleep(0.08)
        cpu, position = child.cpu_times(), send(bar, PBM_GETPOS, 0, 0)
        time.sleep(0.32)
        assert child.cpu_times() == cpu and position == send(bar, PBM_GETPOS, 0, 0)
        print(_label(u.GetDlgItem(self.window, STATUS)), position, flush=True)

    def resume(self):
        send(self.window, WM_COMMAND, PAUSE, 0)

    def cancel(self):
        children = self.proc.children(recursive=True)
        u.PostMessageW(self.window, WM_CLOSE, 0, 0)
        assert self.proc.wait(8) == 2
        assert not psutil.wait_procs(children, timeout=3)[1]

    def result(self):
        data, _ = self.proc.communicate(timeout=60)
        assert self.proc.returncode == 0
        return Path(data.decode().strip())


def _parallel(app, root, archive, tasks):
    """Проверяет два слота, очередь на возобновление и отмену замороженного ядра."""
    def extract(name):
        parent = root / name
        parent.mkdir()
        return _Task(app, "extract", archive, parent / "many", tasks)

    first = extract("a")
    second = extract("b")
    first.running()
    second.running()
    third = extract("c")
    third.queued()
    first.pause()
    third.running()
    first.resume()
    time.sleep(0.1)
    assert not u.IsWindowEnabled(first.button)
    second.cancel()
    first.running()
    first.cancel()
    third.cancel()
    print("OK parallel, queued resume")


def _check(app, root, tasks, process, original):
    source = root / "data"
    source.mkdir()
    rng = random.Random(731)
    expected = {}
    for i in range(128):
        data = rng.randbytes(1 << 20) + b"zyl" * (1 << 19)
        name = f"{i}.bin"
        (source / name).write_bytes(data)
        expected[name] = hashlib.sha256(data).digest()
    archive = root / "many.zip"
    with zipfile.ZipFile(archive, "w") as z:
        for i in range(15000):
            z.writestr(f"{i}.txt", str(i))

    first = _Task(app, "extract", archive, root / "many", tasks)
    first.running()
    second = _Task(app, "create", source, root / "done.zip", tasks)
    second.queued()
    third = _Task(app, "create", source, root / "cancel.zip", tasks)
    third.queued()
    third.cancel()
    assert not (root / "cancel.zip").exists()
    first.pause()
    second.pause()
    first.resume()
    first.running()
    first.cancel()
    second.resume()
    packed = second.result()
    with zipfile.ZipFile(packed) as z:
        assert {Path(n).name: hashlib.sha256(z.read(n)).digest() for n in z.namelist()} == expected
    last = _Task(app, "extract", archive, root / "many", tasks)
    last.pause()
    last.cancel()
    last = _Task(app, "extract", archive, root / "many", tasks)
    last.pause()
    last.resume()
    folder = last.result()
    assert {p.name: hashlib.sha256(p.read_bytes()).digest() for p in folder.iterdir()} == {
        f"{i}.txt": hashlib.sha256(str(i).encode()).digest() for i in range(15000)}
    if len(original) >= 16 and psutil.virtual_memory().available >= 4 << 30:
        process.cpu_affinity(original)
        _parallel(app, root, archive, tasks)
    assert not list(root.rglob(".zyl-work-*"))
    print("OK SHA-256, queue, pause, resume, cancel")


if __name__ == "__main__":
    process = psutil.Process()
    original = process.cpu_affinity()
    tasks = []
    with tempfile.TemporaryDirectory(dir="build") as tmp:
        try:
            process.cpu_affinity(original[:2])
            _check(Path(sys.argv[1]).resolve(), Path(tmp).resolve(), tasks, process, original)
        finally:
            process.cpu_affinity(original)
            for task in tasks:
                if task.proc.poll() is None:
                    task.proc.kill()
                    task.proc.wait()
                task.proc.stdout.close()
