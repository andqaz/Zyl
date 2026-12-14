"""Проверяет отмену Windows ZIP через окно прогресса на изолированных данных.
Сравнивает SHA-256, следит за процессами и сохранностью уже занятого имени.
"""

import hashlib
import random
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import psutil
from operation_queue import BAR, PBM_GETPOS, WM_COMMAND
from viewer_controls import enum, send, u, wait


def digest(path):
    """Возвращает контрольную сумму файла без загрузки всего архива в память."""
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.digest()


def cancel(app, source, target, phase, password):
    """Отменяет операцию при достижении заданного процента и проверяет очистку."""
    mode = "create" if source.is_dir() else "extract"
    args = [app / "Zyl.Progress.exe", mode, source, target]
    if password:
        args.append("--password")
    parent = target.parent
    before = set(parent.iterdir())
    start = time.monotonic()
    with psutil.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
        try:
            proc.stdin.write((password + "\n").encode())
            proc.stdin.close()
            window = wait(
                lambda: next((w for w in enum(proc.pid) if u.GetDlgItem(w, BAR)), None),
                "progress",
            )
            bar = u.GetDlgItem(window, BAR)
            while time.monotonic() - start < 35 and proc.poll() is None:
                value = send(bar, PBM_GETPOS, 0, 0)
                if value >= phase and value < 100:
                    children = proc.children(recursive=True)
                    if children:
                        break
                time.sleep(0.005)
            else:
                raise RuntimeError((mode, phase, proc.poll(), value))
            stop = time.monotonic()
            u.PostMessageW(window, WM_COMMAND, 2, 0)
            code = proc.wait(timeout=10)
            alive = psutil.wait_procs(children, timeout=3)[1]
            if (
                code != 2
                or alive
                or set(parent.iterdir()) != before
                or target.read_bytes() != b"keep"
            ):
                raise RuntimeError((code, alive, set(parent.iterdir()) - before))
            print(
                mode,
                "AES" if password else "plain",
                value,
                round(time.monotonic() - stop, 3),
                flush=True,
            )
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()


def run(app, root):
    """Создаёт два архива и проверяет исходники после каждой серии отмен."""
    src = root / "input"
    src.mkdir()
    rng = random.Random(141)
    for i in range(384):
        (src / f"{i}.bin").write_bytes(rng.randbytes(1 << 20) + bytes(1 << 20))
    original = {p.name: digest(p) for p in src.iterdir()}
    packed = root / "existing.zip"
    packed.write_bytes(b"keep")
    dest = root / "output"
    dest.write_bytes(b"keep")
    for password in ("", "test"):
        archive = root / ("secure.zip" if password else "plain.zip")
        subprocess.run(
            [
                app / "7z.exe",
                "a",
                "-tzip",
                "-mx=1",
                *(["-ptest", "-mem=AES256"] if password else []),
                archive,
                "*",
            ],
            cwd=src,
            stdout=subprocess.DEVNULL,
            check=True,
        )
        stamp = digest(archive)
        for source, target in ((src, packed), (archive, dest)):
            for phase in (0, 40, 80):
                cancel(app, source, target, phase, password)
        if (
            digest(archive) != stamp
            or {p.name: digest(p) for p in src.iterdir()} != original
        ):
            raise ValueError("Повреждён источник")


if __name__ == "__main__":
    current = psutil.Process()
    current.cpu_affinity(current.cpu_affinity()[:2])
    app = Path(sys.argv[1]).resolve(strict=True)
    with tempfile.TemporaryDirectory(dir=app.parent) as tmp:
        run(app, Path(tmp))
