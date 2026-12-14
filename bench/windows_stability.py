"""Нагрузочная проверка поставляемого Windows CLI на независимых рабочих деревьях.

Сравнивает содержимое по SHA-256, следит за дочерними процессами и ограничивает
длительность команд. Данные отдельного прогона удаляются после проверки.
"""

import argparse
import concurrent.futures
import hashlib
import json
import os
import random
import subprocess
import tempfile
import time
from pathlib import Path

import psutil

FORMATS = (
    "zip",
    "7z",
    "tar",
    "tar.gz",
    "tar.xz",
    "tar.zst",
    "tar.bz2",
    "tar.lz4",
    "cab",
    "iso",
)


def manifest(root: Path) -> dict[str, str]:
    """Возвращает относительные имена и хеши файлов, включая пустые."""
    return {
        p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
        for p in root.rglob("*")
        if p.is_file()
    }


def command(exe: Path, folder: Path, *args: str | Path) -> dict:
    """Измеряет одну команду и проверяет завершение её дочерних процессов."""
    start = time.monotonic()
    proc = psutil.Popen(
        [exe, *args],
        cwd=folder,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        env=dict(os.environ, TEMP=str(folder), TMP=str(folder)),
    )
    seen = set()
    peak = 0
    try:
        while True:
            if time.monotonic() - start > 60:
                raise TimeoutError(args[0])
            try:
                peak = max(peak, proc.memory_info().peak_wset)
                seen.update(proc.children(recursive=True))
            except psutil.NoSuchProcess:
                break
            try:
                proc.wait(timeout=0.025)
                break
            except psutil.TimeoutExpired:
                continue
        _, error = proc.communicate(timeout=3)
        elapsed = time.monotonic() - start
        if proc.returncode:
            raise RuntimeError((args[0], proc.returncode, error[-320:]))
        _, alive = psutil.wait_procs(seen, timeout=3)
        if alive:
            raise RuntimeError(f"Active children: {alive}")
        return {"ms": round(1000 * elapsed, 2), "peak": peak, "children": len(seen)}
    finally:
        if proc.poll() is None:
            seen.update(proc.children(recursive=True))
            proc.kill()
            proc.wait(5)
        for child in seen:
            if child.is_running():
                child.kill()
                child.wait(5)


def exercise(exe: Path, source: Path, expected: dict, index: int) -> dict:
    """Проверяет создание и извлечение без общих выходных путей между задачами."""
    fmt = FORMATS[index % len(FORMATS)]
    row = {"index": index, "format": fmt}
    with tempfile.TemporaryDirectory(dir=source.parent) as tmp:
        folder = Path(tmp)
        archive = folder / ("sample." + fmt)
        dest = folder / "result"
        try:
            row["pack"] = command(
                exe, folder, "pack", "-level", "5", "--", source, archive
            )
            row["size"] = archive.stat().st_size
            row["extract"] = command(exe, folder, "extract", "--", archive, dest)
            actual = manifest(dest)
            if actual != expected:
                raise ValueError(f"Mismatch: {list(actual)[:3]}, count {len(actual)}")
            if set(folder.iterdir()) != {archive, dest}:
                raise RuntimeError("Unclean staging directory")
        except (
            OSError,
            RuntimeError,
            ValueError,
            psutil.Error,
            subprocess.SubprocessError,
        ) as exc:
            row["failure"] = str(exc).replace(tmp, "<temp>")
    return row


def main() -> None:
    """Выполняет серии на одном воспроизводимом наборе и сохраняет компактный отчёт."""
    parser = argparse.ArgumentParser()
    parser.add_argument("exe", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--rounds", type=int, default=4)
    parser.add_argument("--workers", type=int, default=4)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    build = Path(__file__).resolve().parents[1] / "build"
    if build.resolve() != build or build.drive.lower() == "e:":
        raise ValueError(build)
    with tempfile.TemporaryDirectory(dir=build, prefix="cli-stress-") as tmp:
        src = Path(tmp) / "input"
        src.mkdir()
        rng = random.Random(150)
        for i in range(48):
            item = src / f"Папка-{i % 4}" / f"Мәтін {i:02}.bin"
            item.parent.mkdir(exist_ok=True)
            item.write_bytes(rng.randbytes(i * 800) + bytes(i * 500))
        expected = manifest(src)
        report = {
            "workers": args.workers,
            "cpus": psutil.Process().cpu_affinity(),
            "source": hashlib.sha256(
                json.dumps(expected, sort_keys=True).encode()
            ).hexdigest(),
        }
        with concurrent.futures.ThreadPoolExecutor(args.workers) as pool:
            report["runs"] = list(
                pool.map(
                    lambda i: exercise(exe, src, expected, i),
                    range(args.rounds * len(FORMATS)),
                )
            )
        report["source_ok"] = expected == manifest(src)
        args.output.write_text(json.dumps(report, ensure_ascii=False), encoding="utf8")
        failures = [r for r in report["runs"] if "failure" in r]
        print(len(report["runs"]), "runs", len(failures), "failures", failures[:2])
        if failures or not report["source_ok"]:
            raise SystemExit(1)


if __name__ == "__main__":
    main()
