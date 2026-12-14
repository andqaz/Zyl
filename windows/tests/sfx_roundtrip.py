"""Проверяет автономный SFX без соседних DLL через окна создания и распаковки.
Второй аргумент — необязательный тестовый EXE, сохраняющий рабочую папку в ZYL_SFX_TEST_MARKER.
"""
import ctypes
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile
import tarfile
from contextlib import contextmanager

from viewer_controls import cls, enum, label, send, text, u, wait


def window(pid, condition):
    return wait(lambda: next((w for w in enum(pid) if u.IsWindowVisible(w) and condition(w)), None), "SFX window")


def click(hwnd):
    u.PostMessageW(hwnd, 0xF5, 0, 0)


def button(pid, owner, caption):
    return next(c for c in enum(pid, owner) if "BUTTON" in cls(c).upper() and label(c) == caption)


def select(hwnd, index):
    send(hwnd, 0x14E, index, 0)
    send(u.GetParent(hwnd), 0x111, (1 << 16) | (u.GetDlgCtrlID(hwnd) & 0xffff), hwnd)


@contextmanager
def session(args, **options):
    proc = subprocess.Popen(args, **options)
    try:
        yield proc
        assert proc.wait(timeout=15) == 0
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


def author(stub, source, target, password="", policy=0, mode=0, source_password=None):
    args = ["--create", "en", "2"] if source_password is None else ["--archive", "en", "2", "0"]
    with session([stub, *args], stdin=subprocess.PIPE) as proc:
        if source_password is not None:
            proc.stdin.write((source_password + "\n").encode())
        proc.stdin.write(str(source).encode())
        proc.stdin.close()
        w = window(proc.pid, lambda h: label(h).startswith("Create SFX"))
        controls = enum(proc.pid, w)
        edits = [c for c in controls if ".EDIT." in cls(c)]
        combos = [c for c in controls if ".COMBOBOX." in cls(c)]
        go = button(proc.pid, w, "Create SFX")
        wait(lambda: u.IsWindowEnabled(go), "archive ready")
        select(combos[0], mode)
        select(combos[1], policy)
        text(edits[1], password)
        if password:
            text(edits[2], password + "!")
            click(go)
            warning = window(proc.pid, lambda h: cls(h) == "#32770")
            assert any("Passwords do not match." == label(c) for c in enum(proc.pid, warning))
            click(next(c for c in enum(proc.pid, warning) if cls(c) == "Button"))
            wait(lambda: not u.IsWindow(warning), "password warning closed")
        text(edits[2], password)
        if mode == 2:
            text(edits[3], source.name)
            click(button(proc.pid, w, "Wait for the program to exit"))
            clean = button(proc.pid, w, "Then delete the temporary folder")
            wait(lambda: u.IsWindowEnabled(clean), "cleanup option")
            click(clean)
        click(button(proc.pid, w, "Create SFX"))
        dialog = window(proc.pid, lambda h: cls(h) == "#32770")
        edit = wait(lambda: next((c for c in enum(proc.pid, dialog) if cls(c) == "Edit"), None), "filename")
        text(edit, str(target))
        click(u.GetDlgItem(dialog, 1))


def extract(archive, password="", answer=None, folder=None, marker=None, retry=False, use_default=False):
    environment = dict(os.environ)
    if marker:
        environment["ZYL_SFX_TEST_MARKER"] = str(marker)
    with session([archive], env=environment) as proc:
        if password or folder or use_default:
            w = window(proc.pid, lambda h: ".Window." in cls(h) and " — Zyl" in label(h))
            fields = [c for c in enum(proc.pid, w) if ".EDIT." in cls(c)]
            go = button(proc.pid, w, label(w).split(" — ")[0])
            if folder or use_default:
                path = ctypes.create_unicode_buffer(32768)
                send(fields[0], 13, len(path), ctypes.addressof(path))
                assert u.IsWindowEnabled(w) and path.value == str(archive.with_suffix(""))
            if folder:
                browse = next(c for c in enum(proc.pid, w) if "BUTTON" in cls(c).upper() and label(c) in ("Browse…", "Обзор…", "Шолу…"))
                click(browse)
                picker = window(proc.pid, lambda h: cls(h) == "#32770" and u.GetDlgItem(h, 2))
                click(u.GetDlgItem(picker, 2))
                wait(lambda: u.IsWindowEnabled(w), "return from folder picker")
                send(fields[0], 13, len(path), ctypes.addressof(path))
                assert path.value == str(archive.with_suffix(""))
                text(fields[0], str(folder))
                assert not folder.exists()
            if retry:
                text(fields[-1], "incorrect")
                click(go)
                error = window(proc.pid, lambda h: cls(h) == "#32770")
                click(next(c for c in enum(proc.pid, error) if cls(c) == "Button"))
                wait(lambda: u.IsWindowEnabled(go), "retry after wrong password")
            if password:
                text(fields[-1], password)
            click(go)
        if answer:
            dialog = window(proc.pid, lambda h: cls(h) == "#32770" and u.GetDlgItem(h, answer))
            click(u.GetDlgItem(dialog, answer))


def main():
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        stub = root / "Zyl.Sfx.exe"
        shutil.copyfile(sys.argv[1], stub)
        source = root / "Құжат.txt"
        source.write_text("English · Русский · Қазақша", encoding="utf-8")
        for policy in range(3):
            archive = root / f"Архив-{policy}.exe"
            secret = "Құпия" if policy == 2 else ""
            author(stub, source, archive, secret, policy)
            dest = archive.with_suffix("") / source.name
            extract(archive, secret, retry=bool(secret))
            assert dest.read_bytes() == source.read_bytes()
            dest.write_bytes(b"keep")
            newer = source.stat().st_mtime + 120
            os.utime(dest, (newer, newer))
            extract(archive, secret, answer=7 if policy == 0 else None)
            assert dest.read_bytes() == (source.read_bytes() if policy == 1 else b"keep")
            if policy == 2:
                os.utime(dest, (newer - 300, newer - 300))
                extract(archive, secret)
                assert dest.read_bytes() == source.read_bytes()
        # Несколько каталогов и окно более 128 записей проверяют совместное
        # чтение автономного EXE, включая отдельные AES-потоки.
        tree = root / "mixed"
        for i in range(320):
            path = tree / str(i % 8) / f"{i}.bin"
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(i.to_bytes(2, "little") * (i + 1))
        (tree / "large").write_bytes(b"large" * 1_700_000)
        (tree / "empty").mkdir()
        for name, password in (("parallel", ""), ("parallel-aes", "sample-password")):
            archive = root / (name + ".exe")
            author(stub, tree, archive, password=password)
            extract(archive, password=password)
            result = archive.with_suffix("") / tree.name
            assert (result / "empty").is_dir()
            for path in tree.rglob("*"):
                if path.is_file():
                    assert (result / path.relative_to(tree)).read_bytes() == path.read_bytes()
        installed = Path(sys.argv[1]).resolve()
        if (installed.parent / "zyl.exe").exists():
            for ext in ("zip", "tar.gz", "7z"):
                original = root / ("input." + ext)
                secret = ""
                if ext == "zip":
                    with zipfile.ZipFile(original, "w") as z:
                        z.write(source, "nested/" + source.name)
                elif ext == "tar.gz":
                    with tarfile.open(original, "w:gz") as z:
                        z.add(source, "nested/" + source.name)
                else:
                    secret = "source-secret"
                    subprocess.run([installed.parent / "7z.exe", "a", "-p" + secret, original, source.name], cwd=root, check=True, stdout=subprocess.DEVNULL)
                before = original.read_bytes()
                converted = root / ("converted-" + ext + ".exe")
                author(installed, original, converted, password="new-secret", source_password=secret)
                extract(converted, "new-secret")
                content = converted.with_suffix("") / ("" if ext == "7z" else "nested") / source.name
                assert content.read_bytes() == source.read_bytes() and original.read_bytes() == before
        manual = root / "manual.exe"
        author(stub, source, manual, mode=1)
        extract(manual, use_default=True)
        assert (manual.with_suffix("") / source.name).read_bytes() == source.read_bytes()
        chosen = root / "выбрано"
        extract(manual, folder=chosen)
        assert (chosen / source.name).read_bytes() == source.read_bytes()
        if len(sys.argv) > 2:
            temporary = root / "temporary.exe"
            marker = root / "completed.txt"
            author(stub, Path(sys.argv[2]).resolve(), temporary, mode=2)
            extract(temporary, answer=6, marker=marker)
            assert marker.is_file() and not Path(marker.read_text(encoding="utf-8-sig")).exists()
        print("PASS standalone SFX, AES and retry, all conflicts, destination and launch scenarios")


if __name__ == "__main__":
    main()
