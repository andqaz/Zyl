"""Нагрузочная проверка основных контейнеров через установленный CLI.
Использует общие функции замеров и сверки дерева из stress.py.
"""
import json
import os
from pathlib import Path
import platform
import random
import subprocess
import sys
import tempfile

from stress import inventory, measure, sha


def run(base, cli):
    """Сравнивает восстановленные деревья и сохраняет результат каждого формата."""
    report = dict(host=platform.platform(), cpu=os.cpu_count(), binary=sha(cli),
                  version=subprocess.check_output([cli, "--version"]).decode().strip(),
                  seed=1900, cases=[], ok=False)
    with tempfile.TemporaryDirectory(dir=base) as folder:
        work = Path(folder)
        root = work / "input"
        root.mkdir()
        (root / "empty").mkdir()
        rng = random.Random(report["seed"])
        for i in range(100):
            group = root / f"資料-{i:03}"
            group.mkdir()
            for j in range(100):
                content = (b"", b"Zyl text " * j, rng.randbytes(8192), bytes(5000))[j % 4]
                (group / f"Данные-{j:03}.bin").write_bytes(content)
        report["source"] = inventory(root)
        for fmt in ("zip", "7z", "zyl", "iso"):
            row = dict(format=fmt, ok=False)
            report["cases"].append(row)
            try:
                with tempfile.TemporaryDirectory(dir=work) as test:
                    archive = Path(test) / ("data." + fmt)
                    out = Path(test) / "out"
                    row["pack"] = measure(cli, "pack", root, archive)
                    row.update(size=archive.stat().st_size, digest=sha(archive))
                    row["extract"] = measure(cli, "extract", archive, out)
                    row["output"] = inventory(out)
                    row["ok"] = row["output"] == report["source"] and sha(archive) == row["digest"]
            except Exception as error:
                row["error"] = repr(error)
            report["ok"] = len(report["cases"]) == 4 and all(r["ok"] for r in report["cases"])
            (base / "popular.json").write_text(json.dumps(report, indent=2), encoding="utf8")
            print(fmt, row["ok"], flush=True)
    return report["ok"]


if __name__ == "__main__":
    sys.exit(not run(*(Path(arg).resolve(strict=True) for arg in sys.argv[1:])))
