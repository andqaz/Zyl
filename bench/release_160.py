"""Сравнение ZIP на одинаковых данных для README и сайта.

Измеряет время команд до выхода, проверяет содержимое по SHA-256
и удаляет временные файлы после каждой операции.
"""

import argparse
import hashlib
import json
import random
import shutil
import subprocess
import tempfile
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def hashes(folder):
    """Читает дерево без учёта времени изменения."""
    return {
        p.relative_to(folder).as_posix(): hashlib.sha256(p.read_bytes()).digest()
        for p in folder.rglob("*")
        if p.is_file()
    }


def measure(command, cwd):
    """Возвращает длительность успешной операции в миллисекундах."""
    start = time.perf_counter()
    subprocess.run(command, cwd=cwd, check=True, stdout=subprocess.DEVNULL, timeout=180)
    return round((time.perf_counter() - start) * 1000, 1)


def compare(zyl, seven, work):
    """Чередует порядок программ. Для чтения используется один и тот же ZIP."""
    src = work / "src"
    src.mkdir()
    rng = random.Random(160)
    for i in range(2000):
        folder = src / f"project-{i % 40:02}"
        folder.mkdir(exist_ok=True)
        size = rng.randint(256, 131072)
        data = (
            rng.randbytes(size)
            if i % 4 == 0
            else (f"item {i} ".encode() + rng.randbytes(56)) * (size // 64)
        )
        (folder / f"item-{i}.dat").write_bytes(data)
    expected = hashes(src)
    sample = work / "sample.zip"
    with zipfile.ZipFile(sample, "w", zipfile.ZIP_DEFLATED) as archive:
        for p in sorted(src.rglob("*.dat")):
            archive.write(p, p.relative_to(src))
    results = []
    for turn in range(7):
        for step in range(3):
            i = (turn + step) % 3
            output = work / "out.zip"
            dest = work / "dest"
            create = [
                [zyl, "pack", src, output],
                [seven, "a", "-tzip", output, "*"],
                ["tar.exe", "-a", "-cf", output, "."],
            ][i]
            ms = measure(create, src)
            with zipfile.ZipFile(output) as archive:
                actual = {
                    Path(n).as_posix(): hashlib.sha256(archive.read(n)).digest()
                    for n in archive.namelist()
                    if not n.endswith("/")
                }
                assert actual == expected
            if i == 2:
                dest.mkdir()
            extract = [
                [zyl, "extract", sample, dest],
                [seven, "x", sample, f"-o{dest}"],
                ["tar.exe", "-xf", sample, "-C", dest],
            ][i]
            elapsed = measure(extract, work)
            assert hashes(dest) == expected
            results.append(
                dict(
                    turn=turn,
                    app=["Zyl", "7-Zip", "Windows tar"][i],
                    pack=ms,
                    extract=elapsed,
                    size=output.stat().st_size,
                )
            )
            output.unlink()
            shutil.rmtree(dest)
    assert hashes(src) == expected
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("zyl", type=Path)
    parser.add_argument("seven", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    build = ROOT / "build"
    if build.resolve() != build or build.drive.lower() == "e:":
        raise ValueError(build)
    with tempfile.TemporaryDirectory(dir=build, prefix="release-zip-") as tmp:
        rows = compare(args.zyl.resolve(), args.seven.resolve(), Path(tmp))
    args.output.write_text(json.dumps(rows, indent=2), encoding="utf8")
