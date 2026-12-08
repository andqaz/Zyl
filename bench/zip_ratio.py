"""Сравнивает ZIP Deflate на неизменном каталоге, проверяя SHA-256 файлов, каталоги и фактические методы."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import random
import statistics
import subprocess
import tempfile
import time
import zipfile


def digest(stream):
    """Возвращает SHA-256 потока без загрузки большого файла в оперативную память."""
    return hashlib.file_digest(stream, "sha256").hexdigest() if hasattr(hashlib, "file_digest") else _stream_hash(stream)


def _stream_hash(stream):
    result = hashlib.sha256()
    for block in iter(lambda: stream.read(1 << 20), b""):
        result.update(block)
    return result.hexdigest()


def main():
    """Упаковывает источник в чередующемся порядке, сверяет содержимое и сохраняет измерения в JSON."""
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("--zyl", type=Path, default=Path("build/zyl.exe"))
    parser.add_argument("--previous", type=Path)
    parser.add_argument("--installed-windows", action="store_true",
                        help="Измерять установленное окно прогресса Zyl и графический 7-Zip")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--rounds", type=int, default=3)
    args = parser.parse_args()
    root = args.source.resolve()
    expected = {}
    total = 0
    for path in root.rglob("*"):
        name = path.relative_to(root).as_posix()
        if path.is_dir():
            expected[name] = None
        else:
            with path.open("rb") as file:
                expected[name] = digest(file)
            total += path.stat().st_size
    seven = Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
    commands = {}
    for level in (1, 5):
        commands[f"Zyl {level}"] = [args.zyl.resolve(), "pack", "-j", "8", "-level", str(level), root, "{out}"]
        commands[f"7-Zip {level}"] = [seven, "a", "-tzip", "-mm=Deflate", f"-mx={level}", "-mmt=8", "{out}", "."]
    if args.previous:
        commands["Previous Zyl 5"] = [args.previous.resolve(), "pack", "-j", "8", "-level", "5", root, "{out}"]
    if args.installed_windows:
        local = Path(os.environ["LOCALAPPDATA"])
        prefs = json.loads((local / "Zyl/preferences.json").read_text(encoding="utf-8-sig"))
        level = (1, 5, 9)[prefs.get("Level", 0)]
        threads = prefs.get("PackThreads", 0) or 8
        commands = {
            f"Zyl Win32 {level}": [local/"Programs/Zyl/Zyl.Progress.exe", "create", root, "{out}"],
            f"7-Zip GUI {level}": [seven.with_name("7zG.exe"), "a", "-tzip", "-mm=Deflate",
                                   f"-mx={level}", f"-mmt={threads}", "{out}", "."],
        }
    results = {name: [] for name in commands}
    with tempfile.TemporaryDirectory() as folder:
        output = Path(folder) / "archive.zip"
        rng = random.Random(7319)
        for _ in range(args.rounds):
            order = list(commands)
            rng.shuffle(order)
            for name in order:
                call = [output if part == "{out}" else part for part in commands[name]]
                start = time.perf_counter()
                subprocess.run(call, cwd=root, check=True, stdout=subprocess.DEVNULL)
                seconds = time.perf_counter() - start
                with zipfile.ZipFile(output) as archive:
                    actual = {}
                    for member in archive.infolist():
                        key = member.filename.rstrip("/")
                        if key in actual or member.compress_type not in (0, 8):
                            raise ValueError(member.filename)
                        if member.is_dir():
                            actual[key] = None
                        else:
                            with archive.open(member) as file:
                                actual[key] = digest(file)
                    if actual != expected:
                        raise ValueError(f"Состав или SHA-256 отличается: {name}")
                results[name].append({"seconds": round(seconds, 4), "bytes": output.stat().st_size})
                output.unlink()
    report = {"source_bytes": total, "files": sum(v is not None for v in expected.values()), "entries": len(expected),
              "rounds": results, "median_seconds": {k: statistics.median(r["seconds"] for r in v) for k, v in results.items()}}
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
