"""Проверяет, что Win32-просмотрщик показывает записи для каждого формата.

Образы WIM и RAR создают сторонние программы, IMG содержит ISO. Проверка
использует настоящий ListView и закрывает только собственные окна.
"""

import shutil
import subprocess as sp
import sys
import tempfile
import time
from pathlib import Path

from viewer_controls import enum, send, u


def check(executable, archive):
    """Ждёт заполнения списка файлов, возвращает его размер или ноль."""
    with sp.Popen([executable, "browse", archive]) as proc:
        try:
            until = time.monotonic() + 8
            while time.monotonic() < until and proc.poll() is None:
                for hwnd in enum(proc.pid):
                    rows = u.GetDlgItem(hwnd, 305)
                    if rows and u.IsWindowVisible(hwnd):
                        count = send(rows, 0x1004, 0, 0)
                        if count > 0:
                            return count
                time.sleep(0.04)
            return 0
        finally:
            for hwnd in enum(proc.pid):
                u.PostMessageW(hwnd, 16, 0, 0)
            try:
                proc.wait(3)
            except sp.TimeoutExpired:
                proc.kill()


def main():
    """Собирает минимальные архивы и проверяет все расширения из общего каталога."""
    app = Path(sys.argv[1]).resolve()
    repo = Path(__file__).resolve().parents[2]
    sys.path.insert(0, str(repo / "shared"))
    from file_formats import formats

    failed = []
    with tempfile.TemporaryDirectory(dir=repo / "build") as tmp:
        root = Path(tmp)
        source = root / "note.txt"
        source.write_bytes(b"Zyl test" * 256)
        for ext in [f.ext for f in formats()]:
            path = root / ("sample." + ext)
            if ext == "img":
                shutil.copyfile(root / "sample.iso", path)
            else:
                if ext == "rar":
                    cmd = [
                        repo / "build/rar/tools/Rar.exe",
                        "a",
                        "-idq",
                        path,
                        source.name,
                    ]
                elif ext == "wim":
                    cmd = [app / "7z.exe", "a", "-twim", path, source.name]
                else:
                    cmd = [app / "zyl.exe", "pack", source, path]
                result = sp.run(
                    cmd, cwd=root, check=False, capture_output=True, timeout=30
                )
                if result.returncode:
                    failed.append(ext)
                    print(ext, "pack failed", result.stderr[:140], flush=True)
                    continue
            count = check(app / "Zyl.Desktop.exe", path)
            print(ext, count, flush=True)
            if not count:
                failed.append(ext)
    if failed:
        raise RuntimeError(failed)


if __name__ == "__main__":
    main()
