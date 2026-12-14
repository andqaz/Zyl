"""Проверяет встроенные окна Win32, переходы по архивам и очистку копий.
Временная папка и тестовые данные изолированы в дочернем процессе.
"""

import ctypes as c
import io
import os
import subprocess
import sys
import tempfile
import zipfile
from ctypes import wintypes as wt
from pathlib import Path

from PIL import Image
from viewer_controls import choose_folder, cls, enum, label, send, text, u, wait


def focused(window: int) -> int:
    """Получает фактический фокус GUI-потока просмотрщика."""

    class GuiThreadInfo(c.Structure):
        _fields_ = [
            ("size", wt.DWORD),
            ("flags", wt.DWORD),
            ("active", wt.HWND),
            ("focus", wt.HWND),
            ("capture", wt.HWND),
            ("menu", wt.HWND),
            ("move", wt.HWND),
            ("caret", wt.HWND),
            ("rect", wt.RECT),
        ]

    state = GuiThreadInfo()
    state.size = c.sizeof(state)
    assert u.GetGUIThreadInfo(u.GetWindowThreadProcessId(window, None), c.byref(state))
    return state.focus


def archive_bytes(files: dict[str, bytes]) -> bytes:
    """Возвращает ZIP с записями, подготовленными в памяти."""
    stream = io.BytesIO()
    with zipfile.ZipFile(stream, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            z.writestr(name, data)
    return stream.getvalue()


def picture(fmt: str, size: tuple[int, int]) -> bytes:
    """Создаёт одноцветный образец для проверки декодера."""
    stream = io.BytesIO()
    Image.new("RGB", size, (246, 56, 72)).save(stream, fmt, bitmap_format="bmp")
    return stream.getvalue()


def read(hwnd: int) -> str:
    """Читает содержимое Edit в другом процессе."""
    data = c.create_unicode_buffer(512)
    send(hwnd, 13, len(data), c.addressof(data))
    return data.value


def check(exe: Path, root: Path) -> None:
    """Проверяет содержимое диалогов, неизменность архива и снятие блокировки родителя."""
    sample = "Сәлем, Қазақстан!\nПривет, мир!"
    inside = archive_bytes({"readme.md": sample.encode()})
    for i in (4, 3, 2):
        inside = archive_bytes({f"level{i}.zip": inside, "readme.md": sample.encode()})
    secret = root / "secret.txt"
    secret.write_bytes(sample.encode())
    protected = root / "protected.zip"
    subprocess.run(
        [
            exe.parent / "7z.exe",
            "a",
            "-tzip",
            "-mem=AES256",
            "-pTest-123",
            protected,
            secret.name,
        ],
        cwd=root,
        check=True,
        stdout=subprocess.DEVNULL,
    )
    seven = root / "inner.7z"
    subprocess.run(
        [exe.parent / "7z.exe", "a", "-t7z", seven, secret.name],
        cwd=root,
        check=True,
        stdout=subprocess.DEVNULL,
    )
    files = {
        "inner.7z": seven.read_bytes(),
        "level1.zip": inside,
        "protected.zip": protected.read_bytes(),
        "large.txt": b"a" * (2**21 + 1),
        "bad.png": b"broken",
        "wide.png": picture("PNG", (16385, 1)),
        "binary.dat": b"a\0b",
        "empty.txt": b"",
        "utf8.txt": sample.encode("utf-8-sig"),
        "utf16.txt": sample.encode("utf-16"),
        "russian.txt": "Привет".encode("cp1251"),
    }
    formats = ("PNG", "JPEG", "GIF", "BMP", "TIFF", "ICO")
    stream = io.BytesIO()
    Image.new("RGB", (32, 32), "red").save(stream, "ICO")
    files["embedded.ico"] = stream.getvalue()
    for fmt in formats:
        files["image." + fmt.lower()] = picture(fmt, (32, 32))
    outer = root / "outer.zip"
    original = archive_bytes(files)
    outer.write_bytes(original)
    process = subprocess.Popen(
        [exe, "browse", outer], env=dict(os.environ, TEMP=str(root), TMP=str(root))
    )
    pid = process.pid
    get = u.GetDlgItem

    def top(predicate):
        assert process.poll() is None, process.returncode
        return next(
            (h for h in enum(pid) if u.IsWindowVisible(h) and predicate(h)), None
        )

    def viewer(name):
        return wait(lambda: top(lambda h: get(h, 305) and name in label(h)), name)

    def open_item(window, name):
        field, rows = get(window, 306), get(window, 305)
        text(field, name)
        assert send(rows, 0x1004, 0, 0) == 1, name
        send(rows, 0x100, 0x24, 0)
        assert send(rows, 0x1032, 0, 0) == 1
        if name.endswith(".zip"):
            u.PostMessageW(window, 273, 309, 0)
        else:
            u.PostMessageW(rows, 0x100, 32, 1)

    def preview(name, expected=None):
        h = wait(
            lambda: top(
                lambda x: (
                    (get(x, 481) and name in label(x))
                    or (
                        cls(x) == "#32770"
                        and (get(x, 1) or get(x, 2))
                        and not get(x, 305)
                        and not get(x, 116)
                    )
                )
            ),
            name,
        )
        assert get(h, 481), name
        if expected is not None:
            assert u.IsWindowVisible(get(h, 481))
            assert read(get(h, 481)) == expected.replace("\n", "\r\n")
        else:
            assert u.IsWindowVisible(get(h, 482)) and "×" in label(h)
        target = get(h, 481 if expected is not None else 482)
        assert focused(h) == target, (name, focused(h), target)
        # Повтор WM_KEYDOWN от удерживаемой клавиши не закрывает окно.
        send(target, 0x100, 32, (1 << 30) | 1)
        send(target, 0, 0, 0)
        assert u.IsWindow(h)
        u.PostMessageW(target, 0x100, 27 if name == "utf16.txt" else 32, 1)
        wait(lambda: not u.IsWindow(h), "close preview")

    def error():
        h = wait(
            lambda: top(
                lambda x: (
                    cls(x) == "#32770"
                    and (get(x, 1) or get(x, 2))
                    and not get(x, 305)
                    and not get(x, 116)
                )
            ),
            "error",
        )
        assert any(label(e) for e in enum(pid, h) if cls(e) == "Static")
        u.PostMessageW(h, 16, 0, 0)
        wait(lambda: not u.IsWindow(h), "close alert")

    def back(child, parent, name):
        u.PostMessageW(child, 273, 308, 0)
        wait(lambda: not u.IsWindow(child) and u.IsWindowEnabled(parent), "return")
        assert read(get(parent, 306)) == name
        assert send(get(parent, 305), 0x1032, 0, 0) == 1

    def clean():
        wait(lambda: not list(root.glob(".zyl-*")), "cleanup")
        wait(lambda: u.IsWindowEnabled(main), "ready")

    try:
        main = viewer(outer.name)
        for name, expected in [
            ("utf8.txt", sample),
            ("utf16.txt", sample),
            ("empty.txt", ""),
            ("russian.txt", "Привет"),
        ]:
            open_item(main, name)
            preview(name, expected)
            clean()
            assert focused(main) == get(main, 305)
        field = get(main, 306)
        text(field, "")
        send(field, 0x102, 32, 1)
        assert read(field) == " "
        print("text OK", flush=True)
        for fmt in formats:
            name = "image." + fmt.lower()
            open_item(main, name)
            preview(name)
            clean()
        open_item(main, "embedded.ico")
        preview("embedded.ico")
        clean()
        print("images OK", flush=True)
        for name in ["large.txt", "wide.png", "bad.png", "binary.dat"]:
            open_item(main, name)
            error()
            clean()
        print("limits OK", flush=True)
        chain = [main]
        for depth in range(1, 4):
            name = f"level{depth}.zip"
            open_item(chain[-1], name)
            child = viewer(name)
            assert not u.IsWindowEnabled(get(child, 302)) and u.IsWindowEnabled(
                get(child, 308)
            )
            chain.append(child)
        open_item(chain[-1], "level4.zip")
        error()
        for depth in (3, 2, 1):
            open_item(chain[-1], "readme.md")
            preview("readme.md", sample)
            back(chain.pop(), chain[-1], f"level{depth}.zip")
        clean()
        print("depth and return OK", flush=True)
        open_item(main, "inner.7z")
        seven_window = viewer("inner.7z")
        open_item(seven_window, secret.name)
        preview(secret.name, sample)
        destination = root / "export"
        destination.mkdir()
        u.PostMessageW(seven_window, 273, 303, 0)
        choose_folder(pid, seven_window, destination)
        exported = wait(
            lambda: next(destination.rglob(secret.name), None), "nested extraction"
        )
        assert exported.read_bytes() == secret.read_bytes()
        back(seven_window, main, "inner.7z")
        clean()
        print("ZIP to 7z OK", flush=True)
        open_item(main, "protected.zip")
        secured = viewer("protected.zip")
        open_item(secured, secret.name)
        prompt = wait(lambda: top(lambda h: get(h, 116)), "password")
        text(get(prompt, 116), "wrong-password")
        u.PostMessageW(prompt, 273, 1, 0)
        wait(lambda: not u.IsWindow(prompt), "retry")
        prompt = wait(lambda: top(lambda h: get(h, 116)), "second password")
        text(get(prompt, 116), "Test-123")
        u.PostMessageW(prompt, 273, 1, 0)
        preview(secret.name, sample)
        back(secured, main, "protected.zip")
        clean()
        assert outer.read_bytes() == original
        u.PostMessageW(main, 16, 0, 0)
        assert process.wait(5) == 0
        print("AES and cleanup OK")
    finally:
        if process.poll() is None:
            print(
                [
                    (label(h), [label(x) for x in enum(pid, h) if cls(x) == "Static"])
                    for h in enum(pid)
                    if u.IsWindowVisible(h)
                ]
            )
            process.kill()
            process.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        check(Path(sys.argv[1]).resolve(), Path(directory))
