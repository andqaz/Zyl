"""Сравнивает ZIP на неизменном дереве Windows. Для распаковки все три
участника получают один и тот же архив; проверка содержимого не входит во время.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import statistics
import subprocess
import tempfile
import time
import zipfile

from zip_ratio import digest


def manifest(root):
    """Возвращает относительные имена каталогов и SHA-256 обычных файлов."""
    result = {}
    for path in root.rglob("*"):
        key = path.relative_to(root).as_posix()
        if path.is_dir():
            result[key] = None
        else:
            with path.open("rb") as stream:
                result[key] = digest(stream)
    return result


def verify_zip(path, expected):
    """Проверяет методы, данные, имена и каталоги, включая неявные родительские."""
    actual = {}
    with zipfile.ZipFile(path) as archive:
        for item in archive.infolist():
            if item.compress_type not in (0, 8):
                raise ValueError(item.compress_type)
            key = item.filename.rstrip("/")
            if item.is_dir():
                actual[key] = None
            else:
                if key in actual:
                    raise ValueError(key)
                with archive.open(item) as stream:
                    actual[key] = digest(stream)
            for parent in Path(key).parents:
                if parent != Path("."):
                    actual[parent.as_posix()] = None
    if actual != expected:
        raise ValueError(f"Archive content mismatch: {path}")


def main():
    """Чередует порядок прогонов и сохраняет времена, размеры и отпечаток входа."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--rounds", type=int, default=3)
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    root = args.source.resolve()
    expected = manifest(root)
    count = sum(value is not None for value in expected.values())
    size = sum((root / name).stat().st_size for name, value in expected.items() if value is not None)
    zyl = Path(os.environ["LOCALAPPDATA"]) / "Programs/Zyl/zyl.exe"
    seven = Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
    shell = Path(__file__).with_name("explorer_zip_io.ps1").resolve()
    names = ["Zyl", "7-Zip", "Windows Explorer"]
    results = {name: [] for name in names}
    with tempfile.TemporaryDirectory(dir=root.parent) as temp:
        work = Path(temp)
        common = work / "reference.zip"

        def measure(name, mode, source, target):
            if name == "Windows Explorer":
                command = ["powershell.exe", "-NoProfile", "-STA", "-ExecutionPolicy", "RemoteSigned",
                           "-File", shell, mode, source, target, str(count), str(size)]
                return float(subprocess.check_output(command, timeout=660).strip())
            if name == "Zyl":
                command = ([zyl, "pack", "-level", "5", "-j", "8", source, target] if mode == "pack"
                           else [zyl, "extract", "-j", "8", source, target])
            else:
                command = ([seven, "a", "-tzip", "-mm=Deflate", "-mx=5", "-mmt=8", target, "."] if mode == "pack"
                           else [seven, "x", "-mmt=8", "-o"+str(target), source])
            start = time.perf_counter()
            subprocess.run(command, cwd=root, stdout=subprocess.DEVNULL, check=True)
            return time.perf_counter() - start

        measure("7-Zip", "pack", root, common)
        verify_zip(common, expected)
        for index in range(args.rounds):
            order = names[index % 3:] + names[:index % 3]
            for name in order:
                archive, dest = work / "candidate.zip", work / "restored"
                pack = measure(name, "pack", root, archive)
                verify_zip(archive, expected)
                extract = measure(name, "extract", common, dest)
                if manifest(dest) != expected:
                    raise ValueError(f"Extracted content mismatch: {name}")
                row = dict(pack_s=round(pack, 4), extract_s=round(extract, 4), zip_bytes=archive.stat().st_size)
                print(index+1, name, row, flush=True)
                results[name].append(row)
                archive.unlink()
                shutil.rmtree(dest)
        with common.open("rb") as stream:
            common_hash = digest(stream)
    report = dict(files=count, directories=len(expected)-count, input_bytes=size,
                  tree_sha256=hashlib.sha256(json.dumps(expected, sort_keys=True).encode()).hexdigest(),
                  reference_zip_sha256=common_hash, rounds=results,
                  medians={name: {k: statistics.median(row[k] for row in rows) for k in rows[0]}
                           for name, rows in results.items()})
    args.output.write_text(json.dumps(report, indent=2)+"\n", encoding="utf-8")


if __name__ == "__main__":
    main()
