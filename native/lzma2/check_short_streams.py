"""Проверяет переключение поиска совпадений на границе 4 КиБ в 7z.

Запускает собранный Zyl и независимо распаковывает результат через 7-Zip.
Временные архивы и исходники создаются в каталоге сборки проекта.
"""

import argparse
import hashlib
import random
import subprocess
import tempfile
from pathlib import Path


def _hashes(folder: Path) -> dict[str, bytes]:
    return {
        p.relative_to(folder).as_posix(): hashlib.sha256(p.read_bytes()).digest()
        for p in folder.rglob("*") if p.is_file()
    }


def _check(zyl: Path, decoder: Path, root: Path) -> None:
    source = root / "source"
    source.mkdir()
    generator = random.Random(73)
    for index, size in enumerate((0, 1, 4095, 4097, 4096, 65536, 23, 16384)):
        (source / f"{index}.bin").write_bytes(generator.randbytes(size))
    expected = _hashes(source)
    for name, options in (
        ("normal", ["-level", "5", "-verify"]),
        ("max", ["-level", "9", "-verify"]),
        ("solid", ["-level", "9", "-solid"]),
        ("protected", ["-level", "9", "-password"]),
    ):
        archive = root / f"{name}.7z"
        target = root / name
        encrypted = "-password" in options
        subprocess.run(
            [zyl, "pack", *options, source, archive],
            input=b"test-only\ntest-only\n" if encrypted else b"",
            check=True, timeout=30, stdout=subprocess.DEVNULL,
        )
        args = [decoder, "x", archive, f"-o{target}"]
        if encrypted:
            invalid = subprocess.run(
                [decoder, "t", archive, "-pwrong"], timeout=30, capture_output=True
            )
            if invalid.returncode == 0:
                raise AssertionError("7-Zip accepted a wrong password")
            args.append("-ptest-only")
        subprocess.run(args, check=True, timeout=30, stdout=subprocess.DEVNULL)
        if _hashes(target) != expected:
            raise AssertionError(f"SHA-256 mismatch: {name}")
        print(name, "OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("zyl", type=Path)
    parser.add_argument("decoder", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "build") as tmp:
        _check(args.zyl.resolve(), args.decoder.resolve(), Path(tmp))
