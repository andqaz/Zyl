"""Запускает тестовую сборку WinUI в отдельной папке build и проверяет оба результата."""

import hashlib
import os
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

import psutil


def wait_for_panel(pid, probe):
    """Ждёт, пока собственная плавающая панель закроет отображение журнала."""
    children = [
        p
        for p in psutil.process_iter(["name", "ppid"])
        if p.info["ppid"] == pid and p.info["name"] == probe.name
    ]
    # На истечение последних карточек требуется 5 с плюс интервал обновления панели.
    _, alive = psutil.wait_procs(children, timeout=12)
    if alive:
        raise TimeoutError(f"WinUI panel did not exit: {[p.pid for p in alive]}")


def check(probe, close_early):
    """Сравнивает ZIP и извлечённые данные с контрольной суммой входа."""
    build = Path(__file__).resolve().parents[2] / "build"
    with tempfile.TemporaryDirectory(dir=build, prefix="async-win-") as tmp:
        root = Path(tmp)
        for folder in ("Input", "Output", "Other"):
            (root / folder).mkdir()
        data = os.urandom(1024 * 1024)
        with zipfile.ZipFile(
            root / "Example.zip", "w", zipfile.ZIP_DEFLATED
        ) as archive:
            for i in range(96):
                name = f"sample-{i}.bin"
                (root / "Input" / name).write_bytes(data)
                archive.writestr(name, data)
        env = dict(os.environ, ZYL_ASYNC_TEST=tmp)
        if close_early:
            env["ZYL_ASYNC_CLOSE"] = "1"
        with subprocess.Popen([probe, "browse", tmp], env=env) as viewer:
            try:
                assert viewer.wait(timeout=100) == 0, viewer.returncode
            finally:
                if viewer.poll() is None:
                    viewer.kill()
                    viewer.wait()
                wait_for_panel(viewer.pid, probe)
        expected = hashlib.sha256(data).digest()
        with zipfile.ZipFile(root / "Result.zip") as archive:
            assert len(archive.namelist()) == 96
            assert all(
                hashlib.sha256(archive.read(n)).digest() == expected
                for n in archive.namelist()
            )
        files = list((root / "Output").rglob("*.bin"))
        assert len(files) == 96 and all(
            hashlib.sha256(f.read_bytes()).digest() == expected for f in files
        )
        print(
            "PASS in-app open without extraction, concurrent WinUI pack + extract, navigation, 192 SHA-256 checks, shutdown"
        )


if __name__ == "__main__":
    for early in (False, True):
        check(Path(sys.argv[1]).resolve(strict=True), early)
