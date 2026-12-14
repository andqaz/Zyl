"""Проверяет локальную группировку файлов при конвертации TAR.GZ в 7z.

Собранный Zyl получает записи неодинаковых размеров по порядку. Внешний
7-Zip независимо проверяет соответствие каждого имени исходным байтам.
"""

import argparse
import hashlib
import io
import subprocess
import tarfile
import tempfile
from pathlib import Path


def fixture(source: Path) -> dict[str, bytes]:
    """Создаёт вход выше порога группировки с пустыми и крупными записями."""
    expected = {}
    with tarfile.open(source, "w:gz", compresslevel=1) as archive:
        for i in range(4200):
            name = f"каталог/данные-{4200 - i:05}." + ("txt", "bin", "log")[i % 3]
            size = 16384 + i % 19
            if i in (0, 33, 290, 4199):
                size = 0
            elif i in (299, 512, 3400):
                size = (2 << 20) + i - 512
            data = (i.to_bytes(4, "little") * (size // 4 + 1))[:size]
            entry = tarfile.TarInfo(name)
            entry.size = size
            archive.addfile(entry, io.BytesIO(data))
            expected[name] = hashlib.sha256(data).digest()
    return expected


def check(zyl: Path, seven: Path, root: Path) -> None:
    """Сверяет структуру и хеши, проверяет очистку временных файлов."""
    source = root / "fixture.tar.gz"
    expected = fixture(source)
    result = root / "output.7z"
    subprocess.run(
        [zyl, "repack-stream", source, result, "1"],
        check=True,
        timeout=120,
        stdout=subprocess.DEVNULL,
    )
    assert not list(root.glob(".zyl-*"))
    dest = root / "tree"
    subprocess.run(
        [seven, "x", result, "-o" + str(dest)],
        check=True,
        timeout=120,
        stdout=subprocess.DEVNULL,
    )
    actual = {
        file.relative_to(dest).as_posix(): hashlib.sha256(file.read_bytes()).digest()
        for file in dest.rglob("*")
        if file.is_file()
    }
    assert actual == expected
    print("Grouped 7z SHA-256 OK", len(actual))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("zyl", type=Path)
    parser.add_argument("seven", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(
        dir=Path(__file__).resolve().parents[2] / "build"
    ) as tmp:
        check(args.zyl.resolve(), args.seven.resolve(), Path(tmp))
