"""Проверяет перепаковку solid RAR5 сборкой Zyl с компактным словарём.

Временные данные создаются в build. RARLAB формирует дальнюю ссылку,
а независимый 7-Zip сверяет опубликованные ZIP и 7z с исходным деревом.
"""

import argparse
import hashlib
import random
import subprocess
import tempfile
from pathlib import Path


def hashes(root: Path) -> dict[str, bytes]:
    """Возвращает контрольные суммы файлов относительно каталога проверки."""
    return {
        p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).digest()
        for p in root.rglob("*")
        if p.is_file()
    }


def check(zyl: Path, rar: Path, seven: Path, root: Path) -> None:
    """Проверяет повтор на полном словаре, повреждение данных и очистку кандидата."""
    source = root / "input"
    source.mkdir()
    rng = random.Random(123)
    first = rng.randbytes(768 << 10)
    (source / "a.bin").write_bytes(first)
    (source / "b.bin").write_bytes(rng.randbytes(3 << 20))
    (source / "c.bin").write_bytes(first)
    archive = root / "far.rar"
    subprocess.run(
        [rar, "a", "-idq", "-m4", "-md16m", "-s", "-ds", archive, "input"],
        cwd=root,
        check=True,
        timeout=60,
    )
    # Случайные данные не должны ужиматься без ссылки через промежуточный файл.
    assert archive.stat().st_size < 4 << 20
    original = archive.read_bytes()
    damaged = bytearray(original)
    damaged[len(damaged) // 2] ^= 1
    broken = root / "broken.rar"
    broken.write_bytes(damaged)
    for ext in ("7z", "zip"):
        dest = root / ("result." + ext)
        for path in (broken, archive):
            proc = subprocess.run(
                [zyl, "repack-stream", path, dest, "1"],
                capture_output=True,
                check=False,
                timeout=60,
            )
            if path == broken:
                assert proc.returncode and not dest.exists()
            else:
                assert proc.returncode == 0, proc.stderr
            assert not list(root.glob(".zyl-*"))
        restored = root / ext
        subprocess.run(
            [seven, "x", dest, "-o" + str(restored)],
            check=True,
            capture_output=True,
            timeout=60,
        )
        assert hashes(restored / "input") == hashes(source)
        assert archive.read_bytes() == original
        print(ext, "SHA-256 OK")


def check_extraction(zyl: Path, rar: Path, root: Path) -> None:
    """Проверяет дальнюю ссылку за границей компактного окна и отказ при порче."""
    source = root / "solid"
    source.mkdir()
    rng = random.Random(778)
    first = rng.randbytes(512 << 10)
    for i in range(20):
        data = first if i in (0, 19) else rng.randbytes(512 << 10)
        (source / f"{i:02}.bin").write_bytes(data)
    archive = root / "long.rar"
    subprocess.run(
        [rar, "a", "-idq", "-m4", "-md16m", "-s", "-ds", archive, "solid"],
        cwd=root,
        check=True,
        timeout=60,
    )
    assert archive.stat().st_size < (10 << 20) - (256 << 10)
    damaged = bytearray(archive.read_bytes())
    damaged[len(damaged) // 2] ^= 1
    broken = root / "bad-solid.rar"
    broken.write_bytes(damaged)
    for workers, path in [(1, archive), (4, archive), (4, broken)]:
        dest = root / f"extract-{workers}-{path.stem}"
        proc = subprocess.run(
            [zyl, "extract", "-progress", "-j", str(workers), "--", path, dest],
            capture_output=True,
            timeout=60,
            check=False,
        )
        if path == broken:
            assert proc.returncode
        else:
            assert proc.returncode == 0, proc.stderr
            assert hashes(dest / "solid") == hashes(source)
    print("solid RAR extraction SHA-256 OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("zyl", "rar", "seven"):
        parser.add_argument("--" + option, required=True, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(
        dir=Path(__file__).resolve().parents[2] / "build"
    ) as tmp:
        check(args.zyl.resolve(), args.rar.resolve(), args.seven.resolve(), Path(tmp))
        check_extraction(args.zyl.resolve(), args.rar.resolve(), Path(tmp))
