"""Проверяет навигацию и поиск Win32 через настоящий виртуальный ListView.
Тест использует ZIP с явными и неявными папками и разными разделителями.
"""

import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

from viewer_controls import choose_folder, cls, enum, send, text, u, wait


def extract_results(pid: int, window: int, rows: int, destination: Path) -> None:
    """Извлекает оба результата через системный диалог и сверяет пути и содержимое."""
    destination.mkdir()
    send(window, 0x111, 343, 0)
    assert send(rows, 0x1032, 0, 0) == 2
    u.PostMessageW(window, 0x111, 344, 0)
    choose_folder(pid, window, destination)
    for path, expected in [
        ("folder10/құжат.txt", b"aa"),
        ("folder2/Вложенная/құжат.txt", b"b"),
    ]:
        file = destination / path
        wait(file.is_file, path)
        assert file.read_bytes() == expected
    wait(lambda: u.IsWindowEnabled(rows), "viewer ready")


def check_viewer(executable: Path, archive: Path, extra: int) -> None:
    """Проверяет порядок папок и область поиска, затем закрывает своё окно."""
    window = None
    with subprocess.Popen([executable, "browse", archive]) as process:
        try:
            window = wait(
                lambda: next(
                    (h for h in enum(process.pid) if u.GetDlgItem(h, 305)), None
                ),
                "archive viewer",
            )
            rows = u.GetDlgItem(window, 305)
            search = u.GetDlgItem(window, 306)

            def settled():
                return not u.GetPropW(window, "ZylViewPending")

            def count():
                wait(settled, "last query")
                return send(rows, 0x1004, 0, 0)

            def enter_first():
                send(rows, 0x100, 0x24, 0)
                send(window, 0x111, 309, 0)

            wait(lambda: count() == 3, "three root folders")
            enter_first()
            assert count() == 2  # folder2 идёт перед folder10.
            for char in "ҚҰЖАТ":
                send(search, 0x102, ord(char), 0)
            assert count() == 1
            scope = u.GetDlgItem(window, 478)
            send(scope, 0xF5, 0, 0)
            assert count() == 2
            extract_results(process.pid, window, rows, archive.parent / "out")
            text(search, "")
            assert count() == 2
            text(search, "size:>=1 size:<2 date:1980-01-01")
            assert count() == 1
            text(search, "size:>18446744073709551615")
            assert count() == 0
            text(search, "date:2025-02-29")
            assert count() == 0
            text(search, "*.txt size:>2")
            assert count() == 0
            text(search, "құ?ат.txt date:<2025-01-01")
            assert count() == 1
            text(search, "*.txt size:>1 date:>=2025-01-01")
            assert count() == 1
            send(rows, 0x100, 0x24, 0)
            send(window, 0x111, 479, 0)
            assert u.GetWindowTextLengthW(search) == 0
            assert count() == 1 and send(rows, 0x1032, 0, 0) == 1
            send(scope, 0xF5, 0, 0)
            send(window, 0x111, 308, 0)
            assert count() == 3
            text(search, "құжат")
            assert count() == 2
            for query in ("*.bin", "size:>0", "құжат", "вложенная"):
                text(search, query)
            assert count() == 1
            enter_first()
            assert count() == 1 + extra
            send(window, 0x111, 308, 0)
            assert count() == 2
            send(window, 0x111, 308, 0)
            assert count() == 3
            header = send(rows, 0x101F, 0, 0)
            point = (10 << 16) | 25
            send(header, 0x201, 1, point)
            send(header, 0x202, 0, point)
            assert count() == 3
            enter_first()
            assert count() == 0  # Последняя по имени папка пуста.
        finally:
            for h in enum(process.pid):
                if h != window and cls(h) == "#32770":
                    u.PostMessageW(h, 16, 0, 0)
            for h in enum(process.pid):
                if u.GetDlgItem(h, 305):
                    u.PostMessageW(h, 16, 0, 0)
            try:
                process.wait(5)
            except subprocess.TimeoutExpired:
                process.kill()
                raise


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp) / "navigation.zip"
        with zipfile.ZipFile(path, "w") as fixture:
            fixture.writestr(
                zipfile.ZipInfo("folder10/құжат.txt", (2025, 1, 1, 0, 0, 0)), b"aa"
            )
            fixture.writestr(zipfile.ZipInfo("folder2/Вложенная/құжат.txt"), b"b")
            fixture.writestr(r"folder2\other.txt", b"c")
            fixture.writestr("z-empty/", b"")
        extra = 10000 if "--large" in sys.argv else 0
        if extra:
            with zipfile.ZipFile(path, "a") as fixture:
                for i in range(extra):
                    fixture.writestr(f"folder2/Вложенная/file{i}.bin", b"")
        check_viewer(Path(sys.argv[1]).resolve(), path, extra)
        print("Win32 navigation, search and sorting OK")
