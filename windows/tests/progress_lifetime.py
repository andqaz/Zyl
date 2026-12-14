"""Проверяет завершение дерева Zyl.Progress при отмене и закрытии владельца.

Создаёт собственные архивы и управляет только окнами запущенного тестом процесса.
Проверяет также отмену владельца при открытом запросе пароля.
"""

import argparse
import subprocess
import tempfile
import time
from pathlib import Path

import psutil
from viewer_controls import enum, u, wait

WM_CLOSE = 0x0010
WM_COMMAND = 0x0111
IDCANCEL = 2
ID_BAR = 113
ID_SECRET = 116


def _window(pid: int, control: int) -> int:
    return wait(lambda: next((w for w in enum(pid) if u.GetDlgItem(w, control)), None), str(control))


def _check(app: Path, mode: str, source: Path, action: str) -> None:
    proc = subprocess.Popen([app / "Zyl.Progress.exe", mode, source])
    children = []
    try:
        owner = _window(proc.pid, ID_BAR)
        if action == "password":
            _window(proc.pid, ID_SECRET)
        else:
            parent = psutil.Process(proc.pid)
            children = wait(lambda: parent.children(recursive=True), "запуск ядра")
        started = time.monotonic()
        if action == "kill":
            proc.kill()
        elif action == "cancel":
            u.PostMessageW(owner, WM_COMMAND, IDCANCEL, 0)
        else:
            u.PostMessageW(owner, WM_CLOSE, 0, 0)
        code = proc.wait(timeout=8)
        _, alive = psutil.wait_procs(children, timeout=3)
        if alive or (action != "kill" and code != 2):
            raise RuntimeError(f"{mode} {action}: код {code}, активны {alive}")
        if action != "kill" and list(source.parent.glob(".zyl-work-*")):
            raise RuntimeError("После отмены остался рабочий каталог")
        print(mode, action, round(time.monotonic() - started, 3), flush=True)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        for child in children:
            if child.is_running():
                child.kill()
                child.wait(5)


def _unlock(app: Path, source: Path, expected: bytes) -> None:
    """Проверяет повторный запуск рабочего потока после ввода пароля."""
    proc = subprocess.Popen([app / "Zyl.Progress.exe", "extract", source], stdout=subprocess.PIPE)
    try:
        dialog = _window(proc.pid, ID_SECRET)
        edit = u.GetDlgItem(dialog, ID_SECRET)
        for char in "test":
            u.SendMessageW(edit, 0x0102, ord(char), 0)  # WM_CHAR
        u.PostMessageW(dialog, WM_COMMAND, 1, 0)
        output, _ = proc.communicate(timeout=10)
        if proc.returncode or not output.strip():
            raise RuntimeError(f"Ошибка распаковки с паролем: {proc.returncode}")
        path = Path(output.decode("utf-8").strip())
        if path.is_dir():
            path /= "sample.txt"
        if path.read_bytes() != expected:
            raise ValueError("Содержимое файла изменилось")
        print("password retry OK", flush=True)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


def main() -> None:
    """Запускает проверки на временных данных рядом с тестовой сборкой."""
    parser = argparse.ArgumentParser()
    parser.add_argument("app", type=Path)
    args = parser.parse_args()
    app = args.app.resolve(strict=True)
    with tempfile.TemporaryDirectory(dir=app.parent) as tmp:
        root = Path(tmp)
        source = root / "input"
        source.mkdir()
        with (source / "data.bin").open("wb") as output:
            output.truncate(256 << 20)
        archive = root / "data.zip"
        subprocess.run([app / "zyl.exe", "pack", source, archive], check=True)
        sample = root / "sample.txt"
        sample.write_text("test", encoding="utf-8")
        locked = root / "locked.zip"
        subprocess.run([app / "7z.exe", "a", "-tzip", "-ptest", "-mem=AES256", locked, sample],
                       stdout=subprocess.DEVNULL, check=True)
        _check(app, "extract", locked, "password")
        expected = sample.read_bytes()
        sample.unlink()
        _unlock(app, locked, expected)
        for action in ("cancel", "close", "kill"):
            for mode, path in (("create", source), ("extract", archive)):
                _check(app, mode, path, action)


if __name__ == "__main__":
    main()
