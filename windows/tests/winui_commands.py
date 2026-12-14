"""Проверяет быстрые команды Проводника на одинаковом наборе файлов.

Сравнивает старую и новую сборки с момента запуска до выхода, проверяет
SHA-256 каждого элемента и отдельно отслеживает загрузку XAML при распаковке.
"""

import argparse
import hashlib
import json
import subprocess
import tempfile
import time
import zipfile
from pathlib import Path

import psutil


def digest(data: bytes) -> str:
    """Вычисляет контрольную сумму содержимого файла."""
    return hashlib.sha256(data).hexdigest()


def run(exe: Path, verb: str, source: Path, output: Path) -> dict:
    """Измеряет команду до выхода, возвращает длительность и наличие XAML."""
    start = time.perf_counter()
    process = subprocess.Popen(
        [exe, verb, source, output], stdout=subprocess.DEVNULL, cwd=exe.parent
    )
    monitor = psutil.Process(process.pid)
    xaml = False
    samples = 0
    while process.poll() is None:
        if time.perf_counter() - start > 90:
            raise TimeoutError(f"{exe}: {verb}")
        if verb == "extract":
            try:
                xaml |= any(
                    Path(m.path).name.lower() == "microsoft.ui.xaml.dll"
                    for m in monitor.memory_maps()
                )
                samples += 1
            except (psutil.NoSuchProcess, psutil.AccessDenied):
                pass
        try:
            process.wait(timeout=0.15)
        except subprocess.TimeoutExpired:
            continue
    elapsed = round(1000 * (time.perf_counter() - start), 1)
    assert process.returncode == 0, process.returncode
    return {
        "exe": exe.name,
        "verb": verb,
        "ms": elapsed,
        "xaml": xaml,
        "samples": samples,
    }


def main() -> None:
    """Проверяет только временные копии, пишет отчёт в указанный JSON."""
    args = argparse.ArgumentParser()
    for key in ("legacy", "current", "source", "report"):
        args.add_argument(key, type=Path)
    opt = args.parse_args()
    results = []
    src = opt.source.resolve()
    expected = {
        p.relative_to(src).as_posix(): digest(p.read_bytes())
        for p in src.rglob("*")
        if p.is_file()
    }
    assert expected
    with tempfile.TemporaryDirectory(dir=opt.report.parent) as temp:
        root = Path(temp).resolve()
        apps = [opt.legacy.resolve(), opt.current.resolve()]
        for verb, count in [("create", 6), ("extract", 4)]:
            for i in range(count):
                apps.reverse()
                for app in apps:
                    target = root / f"run{len(results)}"
                    target.mkdir()
                    archive = target / "data.zip"
                    if verb == "create":
                        result = run(app, verb, src, archive)
                        with zipfile.ZipFile(archive) as z:
                            actual = {
                                n: digest(z.read(n))
                                for n in z.namelist()
                                if not n.endswith("/")
                            }
                        result["bytes"] = archive.stat().st_size
                        reference = archive
                    else:
                        result = run(app, verb, reference, archive)
                        files = [p for p in target.rglob("*") if p.is_file()]
                        actual = {
                            Path(*p.relative_to(target).parts[1:]).as_posix(): digest(
                                p.read_bytes()
                            )
                            for p in files
                        }
                    assert actual == expected, (
                        len(actual),
                        list(actual)[:2],
                        list(expected)[:2],
                    )
                    result["sha256_ok"] = len(actual)
                    results.append(result)
                    print(result, flush=True)
                    opt.report.write_text(
                        json.dumps(results, indent=2), encoding="utf8"
                    )


if __name__ == "__main__":
    main()
