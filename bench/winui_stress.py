"""Измеряет повторное открытие большого ZIP в одном окне WinUI.

Запускает драйвер UI Automation, следит за завершением дерева процессов
и удаляет изолированные входные данные после проверки.
"""

import argparse
import ctypes
import json
import os
import subprocess
import tempfile
import time
import zipfile
from pathlib import Path

import psutil


def run(exe: Path, size: int, rounds: int, report: dict) -> None:
    """Записывает метрики, проверяет штатное закрытие и отсутствие дочерних процессов."""
    build = Path(__file__).resolve().parents[1] / "build"
    if build.resolve() != build or build.drive.lower() == "e:":
        raise ValueError(build)
    with tempfile.TemporaryDirectory(prefix="ui-stress-", dir=build) as tmp:
        source = Path(tmp) / "input"
        source.mkdir()
        archive = source / "sample.zip"
        with zipfile.ZipFile(archive, "w") as z:
            for i in range(size):
                z.writestr(f"Данные-{i:07}.txt", b"")
        env = dict(os.environ, TEMP=tmp, TMP=tmp)
        app = psutil.Popen([exe, "browse", archive], env=env)
        children = set()
        try:
            with subprocess.Popen(
                [
                    "powershell.exe",
                    "-NoProfile",
                    "-Sta",
                    "-ExecutionPolicy",
                    "RemoteSigned",
                    "-File",
                    Path(__file__).with_suffix(".ps1"),
                    str(app.pid),
                    str(size),
                    str(rounds),
                ],
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                env=env,
            ) as driver:
                limit = time.monotonic() + 60 + rounds * 6
                raw = None
                while driver.poll() is None:
                    if time.monotonic() > limit or app.poll() is not None:
                        driver.kill()
                        break
                    try:
                        children.update(app.children(recursive=True))
                    except psutil.NoSuchProcess:
                        break
                    try:
                        raw = driver.communicate(timeout=0.1)[0]
                        break
                    except subprocess.TimeoutExpired:
                        continue
                if raw is None:
                    raw = driver.communicate(timeout=5)[0]
                logs = raw.decode("utf8", "replace")
                report["samples"] = [
                    json.loads(line)
                    for line in logs.splitlines()
                    if line.startswith("{")
                ]
                if driver.returncode or len(report["samples"]) != 2 * rounds + 4:
                    raise RuntimeError(logs[-700:])
        finally:
            started = time.monotonic()
            if app.poll() is None:
                from ctypes import wintypes

                user = ctypes.windll.user32
                callback = ctypes.WINFUNCTYPE(
                    wintypes.BOOL, wintypes.HWND, wintypes.LPARAM
                )

                @callback
                def close(hwnd, _):
                    pid = wintypes.DWORD()
                    user.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
                    if pid.value == app.pid and user.IsWindowVisible(hwnd):
                        user.PostMessageW(hwnd, 16, 0, 0)
                    return True

                user.EnumWindows(close, 0)
                try:
                    app.wait(5)
                except psutil.TimeoutExpired:
                    app.kill()
                    app.wait(5)
                    report["forced"] = True
            report["close_ms"] = round((time.monotonic() - started) * 1000)
            report["exit"] = app.returncode
            report["children_seen"] = len(children)
            alive = [p for p in children if p.is_running()]
            report["leftover"] = len(alive)
            for child in alive:
                child.kill()
                child.wait(5)
        if alive or app.returncode or report.get("forced"):
            raise RuntimeError("Process lifetime")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--size", type=int, default=100000)
    parser.add_argument("--rounds", type=int, default=20)
    args = parser.parse_args()
    results = {"entries": args.size, "rounds": args.rounds}
    try:
        run(args.exe.resolve(strict=True), args.size, args.rounds, results)
    finally:
        args.output.write_text(json.dumps(results, indent=2), encoding="utf8")
        print(results.get("samples", [])[-2:], results.get("exit"))
