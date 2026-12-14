"""Проверяет отмену записи одного файла в автономном SFX Windows.
Работает только с собственными окнами и временными архивами.
"""

import random
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from cancel_stages import digest
from sfx_roundtrip import author, button, click, window
from viewer_controls import cls, enum, label, send, text, u, wait


def stop(proc, w, go, phase):
    """Останавливает работу по показанию индикатора и закрывает вернувшийся диалог."""
    bar = wait(
        lambda: next(
            (
                c
                for c in enum(proc.pid, w)
                if "PROGRESS" in cls(c).upper() and u.IsWindowVisible(c)
            ),
            None,
        ),
        "bar",
    )
    deadline = time.monotonic() + 25
    while time.monotonic() < deadline:
        value = send(bar, 0x408, 0, 0)
        if phase <= value < 100 and not u.IsWindowEnabled(go):
            break
        if proc.poll() is not None:
            raise RuntimeError(("finished", phase))
        time.sleep(0.003)
    else:
        raise TimeoutError(phase)
    started = time.monotonic()
    u.PostMessageW(w, 16, 0, 0)
    wait(lambda: u.IsWindowEnabled(go), "cancel complete")
    u.PostMessageW(w, 16, 0, 0)
    if proc.wait(5) not in (0, 2):
        raise RuntimeError("Ошибка SFX")
    print("cancel", phase, value, round(time.monotonic() - started, 3), flush=True)


def check(stub, source, package, secret, phase, create):
    """Проверяет, что отмена не публикует неполный EXE или частично извлечённый файл."""
    args = [stub, "--create", "en", "2"] if create else [package]
    with subprocess.Popen(args, stdin=subprocess.PIPE) as proc:
        try:
            if create:
                proc.stdin.write(str(source).encode())
            proc.stdin.close()
            w = window(
                proc.pid, lambda h: ".Window." in cls(h) and " — Zyl" in label(h)
            )
            edits = [c for c in enum(proc.pid, w) if ".EDIT." in cls(c)]
            go = button(proc.pid, w, label(w).split(" — ")[0])
            if secret:
                if not create:
                    text(edits[-1], secret)
                if create:
                    text(edits[1], secret)
                    text(edits[2], secret)
            if create:
                target = source.parent / "cancelled.exe"
                click(go)
                dialog = window(proc.pid, lambda h: cls(h) == "#32770")
                edit = wait(
                    lambda: next(
                        (c for c in enum(proc.pid, dialog) if cls(c) == "Edit"), None
                    ),
                    "filename",
                )
                text(edit, str(target))
                click(u.GetDlgItem(dialog, 1))
            else:
                target = package.with_suffix("") / source.name
                click(go)
            stop(proc, w, go, phase)
            if target.exists() or list(source.parent.rglob("*.tmp")):
                raise RuntimeError("Остался результат отменённой операции")
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()


if __name__ == "__main__":
    app = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(dir=app.parent) as work:
        root = Path(work)
        stub = root / "Zyl.Sfx.exe"
        shutil.copyfile(app / "Zyl.Sfx.exe", stub)
        source = root / "data.bin"
        with source.open("wb") as f:
            rng = random.Random(141)
            for _ in range(96):
                f.write(rng.randbytes(1 << 20))
        stamp = digest(source)
        for secret in ("", "test"):
            package = root / ("secure.exe" if secret else "plain.exe")
            print(package.name, flush=True)
            author(stub, source, package, secret, mode=1)
            original = digest(package)
            for create in (True, False):
                print("create" if create else "extract", flush=True)
                for phase in (0, 40, 80):
                    check(stub, source, package, secret, phase, create)
            if digest(source) != stamp or digest(package) != original:
                raise RuntimeError("Источник изменён")
