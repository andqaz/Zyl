"""Проверяет закрытие просмотрщика во время чтения ZIP и остановку ядра при потере окна.
Тест использует временный архив и приостанавливает только собственный дочерний процесс.
"""

import argparse
import subprocess
import tempfile
import zipfile
from pathlib import Path

import psutil
from viewer_controls import enum, u, wait


def check_reader(executable, archive, abrupt):
    """Задерживает реальный каталогизатор, затем закрывает или принудительно завершает его родителя."""
    viewer = subprocess.Popen([executable, "browse", archive])
    core = None
    try:
        parent = psutil.Process(viewer.pid)
        core = wait(
            lambda: next(
                (p for p in parent.children() if p.name().lower() == "zyl.exe"), None
            ),
            "catalog process",
        )
        core.suspend()
        if abrupt:
            viewer.kill()
        else:
            window = wait(
                lambda: next(
                    (w for w in enum(viewer.pid) if u.GetDlgItem(w, 305)), None
                ),
                "archive window",
            )
            u.PostMessageW(window, 16, 0, 0)
        viewer.wait(5)
        core.wait(5)
    finally:
        if viewer.poll() is None:
            viewer.kill()
            viewer.wait()
        if core and core.is_running():
            core.kill()
            core.wait(5)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        archive = Path(folder) / "catalog.zip"
        with zipfile.ZipFile(archive, "w") as z:
            for i in range(200000):
                z.writestr(f"catalog/{i:05}.txt", b"")
        for abrupt in [False, True]:
            for _ in range(3):
                check_reader(args.executable.resolve(), archive, abrupt)
            print(
                "OK:",
                "parent termination" if abrupt else "WM_CLOSE during catalog",
                flush=True,
            )
