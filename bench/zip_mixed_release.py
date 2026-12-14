"""Сравнивает ZIP Deflate на существующем наборе из zip-mixed-131.md.

После измерений распаковывает каждую запись в памяти и сверяет её
с исходным SHA-256. Требуются Windows, 7-Zip и локальная сборка Zyl.
"""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import zipfile


def _verify(path, hashes):
    files = set()
    with zipfile.ZipFile(path) as archive:
        for item in archive.infolist():
            if item.is_dir():
                continue
            digest = hashlib.sha256(archive.read(item)).hexdigest()
            if item.filename in files or hashes.get(item.filename) != digest:
                raise ValueError(item.filename)
            files.add(item.filename)
    if files != hashes.keys():
        raise ValueError("Incomplete ZIP")


def _measure(dataset, output):
    src = dataset / "input"
    hashes = json.loads((dataset / "sha256.json").read_text())
    if len(hashes) != 100000:
        raise ValueError("Expected 100,000 files")
    zyl = Path("build/Zyl.Native/zyl.exe").resolve()
    seven = Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
    results = []
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        for i in range(5):
            for tool in ([zyl, seven] if i % 2 == 0 else [seven, zyl]):
                path = Path(tmp) / f"{tool.stem}-{i}.zip"
                args = (["a", "-tzip", "-mx=5", "-mm=Deflate", path, "*"]
                        if tool == seven else ["pack", "-progress", "-level", "5", src, path])
                start = time.perf_counter()
                subprocess.run([tool, *args], cwd=src, check=True, stdout=subprocess.DEVNULL, timeout=300)
                seconds = round(time.perf_counter() - start, 4)
                results.append(dict(tool=tool.stem, warmup=i == 0, seconds=seconds,
                                    size=path.stat().st_size))
                print(results[-1], flush=True)
        for path in Path(tmp).glob("*.zip"):
            _verify(path, hashes)
    output.write_text(json.dumps(results, indent=2) + "\n", encoding="utf8")


if __name__ == "__main__":
    _measure(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
