"""Сравнение Solid64 и прежнего Solid Binary с внешним 7-Zip на локальной копии.
Результаты и временные данные принадлежат отдельному каталогу внутри build.
"""
import hashlib
import json
import os
from pathlib import Path
import platform
import statistics
import subprocess
import sys
import tempfile

from stress import measure, sha


def inventory(root):
    """Хеширует дерево вместе с именами и пустыми каталогами."""
    items = {p.relative_to(root).as_posix(): sha(p) if p.is_file() else None
             for p in root.rglob("*")}
    return hashlib.sha256(json.dumps(items, sort_keys=True).encode()).hexdigest()


def run(base, engine, old, seven):
    """Выполняет три чередующихся прогона, отделяя верификацию от замера."""
    src = base / "input"
    output = base / "solid-results.json"
    report = dict(host=platform.platform(), cpu=os.cpu_count(), source=inventory(src),
                  bytes=sum(p.stat().st_size for p in src.rglob("*") if p.is_file()),
                  files=sum(p.is_file() for p in src.rglob("*")),
                  programs={p.name: sha(p) for p in (engine, old, seven)}, cases=[], ok=False)
    library = old.with_name("zyl-core.dll")
    if library.is_file():
        report["programs"][library.name] = sha(library)
    for threads in (os.cpu_count(), 2):
        os.environ["RAYON_NUM_THREADS"] = str(threads)
        variants = [
            ("old", old, ["pack", "-level", "9", "-solid", "-binary", src]),
            ("compatible", engine, ["pack", "-level", "9", "-solid", "-binary", src]),
            ("wide", engine, ["pack", "-level", "9", "--solid64", "-binary", src]),
            ("7zip", seven, ["a", "-bso0", "-t7z", "-mx=5", "-ms=on", "-mmt=" + str(threads)]),
        ]
        rows = []
        for name, exe, args in variants:
            row = dict(name=name, threads=threads, flags=[str(s) for s in args if s != src], runs=[])
            rows.append(row)
            report["cases"].append(row)
        for i in range(3):
            for j in [(k+i) % len(rows) for k in range(len(rows))]:
                row = rows[j]
                name, exe, args = variants[j]
                with tempfile.TemporaryDirectory(dir=base) as folder:
                    archive = Path(folder) / ("test.7z" if exe == seven else "test.zyl")
                    result = dict(ok=False)
                    row["runs"].append(result)
                    try:
                        if exe == seven:
                            cwd = Path.cwd()
                            try:
                                os.chdir(src)
                                result.update(measure(exe, *args, archive, "."))
                            finally:
                                os.chdir(cwd)
                        else:
                            result.update(measure(exe, *args, archive))
                        result.update(size=archive.stat().st_size, digest=sha(archive))
                        reader = old if name == "compatible" else engine
                        if i == 0:
                            dest = Path(folder) / "out"
                            result["extract"] = measure(reader, "extract", archive, dest)
                            if inventory(dest) != report["source"]:
                                raise RuntimeError("tree mismatch")
                        else:
                            subprocess.run([reader, "test", archive], check=True, timeout=180)
                        result["ok"] = True
                        print(threads, i, name, result["size"], round(result["seconds"],3), flush=True)
                    except Exception as error:
                        result["failure"] = str(error)
                        raise
                    finally:
                        output.write_text(json.dumps(report, indent=2), encoding="utf8")
        for row in rows:
            for key in ("seconds", "size", "peak_bytes"):
                row[key] = statistics.median(r[key] for r in row["runs"])
    if inventory(src) != report["source"]:
        raise RuntimeError("source changed")
    report["ok"] = True
    output.write_text(json.dumps(report, indent=2), encoding="utf8")


if __name__ == "__main__":
    run(*(Path(p).resolve(strict=True) for p in sys.argv[1:]))
