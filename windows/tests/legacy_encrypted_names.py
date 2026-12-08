"""Проверяет подпись кодировки и распаковку зашифрованных старых ZIP через окно Win32."""

import json
import os
import subprocess
import tempfile
import time
import zipfile
from pathlib import Path

from viewer_controls import cls, enum, label, send, text, u, wait


def verify(root, bin, cp, method):
    archive = root / "legacy.zip"
    names = ["Привет.txt", "Каталог/Документ.txt", "Сосед.txt"]
    aliases = ["AAAAAA.txt", "BBBBBBB/CCCCCCCC.txt", "DDDDD.txt"]
    for i, (alias, name) in enumerate(zip(aliases, names)):
        source = root / alias
        source.parent.mkdir(exist_ok=True)
        source.write_bytes(bytes([i + 11]))
    subprocess.run(
        [
            bin / "7z.exe",
            "a",
            "-tzip",
            "-mem=" + method,
            "-pZyl-test-17",
            archive,
            *aliases,
        ],
        cwd=root,
        check=True,
        stdout=subprocess.DEVNULL,
    )
    data = archive.read_bytes()
    for alias, name in zip(aliases, names):
        before = alias.encode()
        after = name.encode("cp" + str(cp))
        assert len(before) == len(after) and data.count(before) == 2
        data = data.replace(before, after)
    archive.write_bytes(data)
    with zipfile.ZipFile(archive) as z:
        assert all(
            e.flag_bits & 1 and not e.flag_bits & (1 << 11) for e in z.infolist()
        )
    catalog = json.loads(subprocess.check_output([bin / "zyl.exe", "catalog", archive]))
    assert {e["Name"] for e in catalog} == set(names)
    assert all(e["Encrypted"] for e in catalog)
    proc = subprocess.Popen([bin / "Zyl.Desktop.exe", "browse", archive])
    try:
        top = lambda: [h for h in enum(proc.pid) if u.IsWindowVisible(h)]
        w = wait(
            lambda: next((h for h in top() if archive.name in label(h)), 0), "viewer"
        )
        get = lambda id: u.GetDlgItem(w, id)
        wait(lambda: f"Авто (CP{cp})" in label(get(357)), "automatic encoding")
        u.SetWindowPos(w, -1, 40, 40, 900, 550, 0x40)
        u.SetForegroundWindow(w)
        assert archive.read_bytes() == data

        def find(name):
            text(get(306), name)
            wait(lambda: send(get(305), 0x1004, 0, 0) == 1, "find " + name)
            send(get(305), 0x100, 0x24, 0)

        def unlock():
            dialog = wait(
                lambda: next((h for h in top() if u.GetDlgItem(h, 116)), 0), "password"
            )
            text(u.GetDlgItem(dialog, 116), "Zyl-test-17")
            u.PostMessageW(dialog, 273, 1, 0)

        for name in ["Привет.txt", "Сосед.txt", "Каталог"]:
            find(name)
        text(get(306), "")
        u.PostMessageW(w, 273, 303, 0)
        unlock()
        wait(
            lambda: all((root / "legacy" / n).is_file() for n in names), "full extract"
        )
        for i, n in enumerate(names):
            assert (root / "legacy" / n).read_bytes() == bytes([i + 11])
        wait(lambda: u.IsWindowEnabled(get(336)), "extract finished")
        find("Каталог")
        dest = root / "selected"
        dest.mkdir()
        u.PostMessageW(w, 273, 344, 0)
        picker = wait(
            lambda: next(
                (
                    h
                    for h in top()
                    if h != w and cls(h) == "#32770" and u.GetDlgItem(h, 1)
                ),
                0,
            ),
            "folder picker",
        )
        edit = wait(
            lambda: next(
                (
                    h
                    for h in enum(proc.pid, picker)
                    if cls(h) == "Edit" and u.GetDlgCtrlID(h) in (1001, 1148, 1152)
                ),
                0,
            ),
            "folder field",
        )
        text(edit, str(dest))
        u.PostMessageW(picker, 273, 1, 0)
        time.sleep(0.35)
        if u.IsWindow(picker):
            u.PostMessageW(picker, 273, 1, 0)
        if not (dest / "Каталог/Документ.txt").exists():
            wait(
                lambda: (
                    (dest / "Каталог/Документ.txt").exists()
                    or any(u.GetDlgItem(h, 116) for h in top())
                ),
                "selected unlock",
            )
            if not (dest / "Каталог/Документ.txt").exists():
                unlock()
        wait(lambda: (dest / "Каталог/Документ.txt").is_file(), "selective extraction")
        assert (dest / "Каталог/Документ.txt").read_bytes() == bytes([12])
        assert len(list(dest.rglob("*.txt"))) == 1
        wait(lambda: u.IsWindowEnabled(get(336)), "selection finished")
        assert {
            p.relative_to(root / "legacy").as_posix()
            for p in (root / "legacy").rglob("*.txt")
        } == set(names)
        print(
            f"Win32 CP{cp} {method}: caption, catalog, full and selected file names and bytes OK",
            flush=True,
        )
    finally:
        for h in enum(proc.pid):
            u.PostMessageW(h, 16, 0, 0)
        try:
            proc.wait(2)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


if __name__ == "__main__":
    bin = Path(os.environ["LOCALAPPDATA"]) / "Programs/Zyl"
    for cp in [866, 1251]:
        for method in ["ZipCrypto", "AES256"]:
            with tempfile.TemporaryDirectory() as td:
                verify(Path(td), bin, cp, method)
