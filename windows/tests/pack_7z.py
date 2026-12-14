"""Проверяет быстрый профиль 7z в Windows CLI с помощью внешнего 7-Zip.

Проверяет структуру каталогов, ручное отключение solid и отсутствие
опубликованного результата при ошибках открытия и конфликтах путей.
"""

import os
import random
import subprocess
import sys
import tempfile
from pathlib import Path


def _run(*args, fail=False):
    result = subprocess.run(args, check=False, capture_output=True, timeout=90)
    assert (result.returncode != 0) == fail, (args, result.stderr)
    return result.stdout


def _check_read_ahead(app, root, seven):
    """Проверяет переходы между папками, пустыми файлами и обычным чтением."""
    src = root / "many"
    for i in range(4104):
        folder = src / f"папка-{i % 8}"
        folder.mkdir(parents=True, exist_ok=True)
        size = (
            (0, 1, (128 << 10) - 1, 128 << 10, (128 << 10) + 1)[i % 5]
            if i < 80
            else 256
        )
        (folder / f"{i:04}.dat").write_bytes(
            (i.to_bytes(2, "little") * ((size + 1) // 2))[:size]
        )
    archive = root / "many.7z"
    _run(app, "pack", src, archive)
    dst = root / "many-out"
    _run(seven, "x", "-y", f"-o{dst}", archive)
    for item in src.rglob("*.dat"):
        assert item.read_bytes() == (dst / item.relative_to(src)).read_bytes()


def _check(app, root):
    seven = (
        Path(sys.argv[2]).resolve(strict=True)
        if len(sys.argv) > 2
        else Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
    )
    _check_read_ahead(app, root, seven)
    src = root / "source"
    nested = src / "Қазақша и русский"
    (nested / "empty").mkdir(parents=True)
    (src / "zero.bin").touch()
    rng = random.Random(731)
    for i in range(4):
        (nested / f"{i}.bin").write_bytes(rng.randbytes(1 << 20))

    for index, options in enumerate([[], ["-solid=false"], ["-progress", "-j", "1"]]):
        archive = root / f"{index}.7z"
        _run(app, "pack", *options, src, archive)
        listing = _run(seven, "l", "-slt", archive)
        assert (b"Solid = -" if index == 1 else b"Solid = +") in listing
        dst = root / f"out{index}"
        _run(seven, "x", "-y", f"-o{dst}", archive)
        for item in src.rglob("*"):
            other = dst / item.relative_to(src)
            if item.is_dir():
                assert other.is_dir()
            else:
                assert item.read_bytes() == other.read_bytes()
        original = archive.read_bytes()
        _run(app, "pack", src, archive, fail=True)
        assert archive.read_bytes() == original

    inside = src / "bad.7z"
    _run(app, "pack", src, inside, fail=True)
    assert not inside.exists()
    assert not list(root.glob(".zyl-*"))


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir="build") as tmp:
        _check(Path(sys.argv[1]).resolve() / "zyl.exe", Path(tmp).resolve())
    print("OK 7z profiles, Unicode, empty entries, nested output and collision")
