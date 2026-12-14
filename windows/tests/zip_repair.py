"""Проверяет предложение восстановления при открытии и проверке ZIP в Windows.
Управляет только собственными окнами и сверяет исходник и обе восстановленные копии.
"""
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

import psutil
from viewer_controls import enum, label, u


def _dialog(process, control):
    end = time.monotonic() + 12
    while time.monotonic() < end:
        for window in enum(process.pid):
            if u.IsWindowVisible(window) and u.GetDlgItem(window, control) and not (control == 20 and u.GetDlgItem(window, 6)):
                return window
        time.sleep(0.04)
    raise RuntimeError([(label(w), process.pid) for w in enum(process.pid)])


def _accept(process):
    offer = _dialog(process, 6)
    u.PostMessageW(offer, 273, 6, 0)


def _result(process):
    result = _dialog(process, 20)
    print([label(h) for h in enum(process.pid, result) if label(h)], flush=True)
    u.PostMessageW(result, 16, 0, 0)
    assert process.wait(8) == 0


def _test(app, root):
    source = root / "broken.zip"
    with zipfile.ZipFile(source, "w") as z:
        z.writestr("ok.txt", b"keep me")
        z.writestr("bad.txt", b"broken data")
        z.writestr("last.txt", b"last", compress_type=zipfile.ZIP_DEFLATED)
    bad = source.read_bytes().replace(b"broken data", b"changed!!!!")
    source.write_bytes(bad)
    with psutil.Popen([app / "Zyl.Progress.exe", "test", source]) as test:
        try:
            _accept(test)
            _result(test)
        finally:
            if test.poll() is None:
                test.kill()
    assert source.read_bytes() == bad
    data = bad[:bad.index(b"PK\x01\x02")]
    source.write_bytes(data)
    desktop = psutil.Popen([app / "Zyl.Desktop.exe", "browse", source])
    try:
        _accept(desktop)
        until = time.monotonic() + 6
        progress = None
        while time.monotonic() < until:
            progress = next((p for p in desktop.children() if p.name() == "Zyl.Progress.exe"), None)
            if progress:
                break
            time.sleep(0.03)
        assert progress is not None
        try:
            _result(progress)
        finally:
            if progress.is_running():
                progress.kill()
        u.PostMessageW(_dialog(desktop, 302), 16, 0, 0)
        desktop.wait(6)
    finally:
        if desktop.poll() is None:
            desktop.kill()
            desktop.wait()
    assert source.read_bytes() == data
    copies = list(root.glob("broken.recovered*.zip"))
    assert len(copies) == 2
    for path in copies:
        with zipfile.ZipFile(path) as z:
            assert {n: z.read(n) for n in z.namelist()} == {"ok.txt": b"keep me", "last.txt": b"last"}
    print("OK ZIP repair")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir="build") as tmp:
        _test(Path(sys.argv[1]).resolve(), Path(tmp).resolve())

