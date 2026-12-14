"""Проверяет фоновую выдачу Win32 на старых кодировках ZIP.
Использует только временные архивы и закрывает окно во время сортировки по типу.
"""

import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

from viewer_controls import enum, label, send, text, u, wait


def fixture(archive: Path, page: int) -> None:
    """Заменяет равнодлинные ASCII-имена в обоих заголовках ZIP без флага UTF-8."""
    names = {
        "AAAAAA.txt": "Привет.txt",
        "BBBBBBB/CCCCCCCC.txt": "Каталог/Документ.txt",
        "DDDDD.txt": "Сосед.txt",
    }
    with zipfile.ZipFile(archive, "w") as z:
        for name in names:
            z.writestr(name, b"test")
        for n in range(10000):
            z.writestr(f"folder{n % 50}/part{n:05}.bin", b"")
    data = archive.read_bytes()
    for alias, name in names.items():
        encoded = name.encode(f"cp{page}")
        assert len(encoded) == len(alias) and data.count(alias.encode()) == 2
        data = data.replace(alias.encode(), encoded)
    archive.write_bytes(data)


def check(exe: Path, archive: Path, page: int) -> None:
    """Проверяет ввод, сортировку вложенных результатов и закрытие с активным запросом."""
    proc = subprocess.Popen([exe, "browse", archive])
    window = None
    try:
        window = wait(
            lambda: next((h for h in enum(proc.pid) if u.GetDlgItem(h, 305)), None),
            "viewer",
        )
        rows, field = (u.GetDlgItem(window, i) for i in (305, 306))

        def idle():
            return not u.GetPropW(window, "ZylViewPending")

        def expect(count):
            wait(lambda: idle() and send(rows, 0x1004, 0, 0) == count, f"{count} rows")

        expect(53)
        wait(
            lambda: f"CP{page}" in label(u.GetDlgItem(window, 357)),
            "automatic encoding",
        )
        for query in ("Привет.txt", "Сосед.txt", "Документ.txt"):
            text(field, "")
            for character in query:
                send(field, 0x102, ord(character), 0)
            expect(1)

        header = send(rows, 0x101F, 0, 0)

        def click(col):
            x = sum(send(rows, 0x101D, i, 0) for i in range(col)) + 18
            point = (10 << 16) | x
            send(header, 0x201, 1, point)
            send(header, 0x202, 0, point)

        text(field, "*.bin")
        expect(10000)
        for col in (1, 2, 2, 0):
            click(col)
            expect(10000)
        for query in ("*.txt", "*part*", "size:>0", "*.bin", "*кумент*"):
            text(field, query)
        expect(1)
        time.sleep(0.1)
        expect(1)
        text(field, "*.bin")
        expect(10000)
        click(1)
        u.PostMessageW(window, 16, 0, 0)
        assert proc.wait(5) == 0
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        for cp in (866, 1251):
            path = Path(tmp) / f"legacy-{cp}.zip"
            fixture(path, cp)
            check(Path(sys.argv[1]).resolve(), path, cp)
            print(f"Win32 CP{cp} background search and close OK")
