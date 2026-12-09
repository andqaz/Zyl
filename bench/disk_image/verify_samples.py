"""Проверяет выпущенные образы на Windows. В манифест входят SHA-256 обычных
файлов, пустые каталоги и цели ссылок без перехода по ним."""

import argparse
import hashlib
import json
import os
import subprocess as sp
import tempfile
from pathlib import Path

from benchmark_images import cold_copy, measure, seven, zyl


def tree(folder):
    entries = {}
    for current, dirs, files in os.walk(folder, followlinks=False):
        for leaf in dirs + files:
            p = Path(current) / leaf
            name = p.relative_to(folder).as_posix()
            if p.is_symlink():
                # 7-Zip записывает абсолютное имя в текущем каталоге назначения,
                # Zyl переносит ту же цель вместе с извлечённым деревом.
                resolved = Path(os.path.abspath(p.parent / os.readlink(p)))
                target = os.path.relpath(
                    Path(os.path.realpath(resolved)).as_posix().removeprefix("//?/"),
                    folder.resolve(),
                )
                if target.split(os.sep)[0] == "..":
                    raise ValueError((p, target))
                entries[name] = ["link", Path(target).as_posix()]
            elif p.is_dir():
                entries[name] = ["dir"]
            else:
                sha = hashlib.sha256()
                with p.open("rb") as f:
                    for block in iter(lambda: f.read(1 << 20), b""):
                        sha.update(block)
                entries[name] = ["file", sha.hexdigest()]
    return entries


def compare(image, work, rounds, manifest_path=None):
    catalog = json.loads(sp.check_output([zyl, "catalog", image]))
    expected = None
    for pair in range(rounds):
        for tool in ["7-Zip", "Zyl"] if pair % 2 == 0 else ["Zyl", "7-Zip"]:
            with tempfile.TemporaryDirectory(dir=work) as tmp:
                folder = Path(tmp)
                src = folder / image.name
                cold_copy(image, src)
                target = folder / "out"
                args = (
                    [zyl, "extract", src, target]
                    if tool == "Zyl"
                    else [seven, "x", "-y", "-o" + str(target), src]
                )
                memory = {}
                seconds, peak = measure(args, memory)
                actual = tree(target)
                if expected is None:
                    expected = actual
                    if manifest_path is not None:
                        manifest_path.write_text(
                            json.dumps(
                                expected, ensure_ascii=False, sort_keys=True, indent=2
                            )
                            + "\n",
                            encoding="utf-8",
                        )
                if actual != expected:
                    raise ValueError("расхождение манифеста " + image.name)
                digest = hashlib.sha256(
                    json.dumps(actual, sort_keys=True).encode()
                ).hexdigest()
                print(
                    json.dumps(
                        {
                            "image": image.name,
                            "tool": tool,
                            "pair": pair + 1,
                            "seconds": seconds,
                            "peak_commit": peak,
                            **memory,
                            "entries": len(catalog),
                            "verified_files": sum(
                                v[0] == "file" for v in actual.values()
                            ),
                            "links": sum(v[0] == "link" for v in actual.values()),
                            "manifest_sha256": digest,
                        }
                    ),
                    flush=True,
                )


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("image", type=Path)
    cli.add_argument("work", type=Path)
    cli.add_argument("--rounds", type=int, default=1)
    cli.add_argument("--manifest", type=Path, help="сохранить эталон путей и SHA-256")
    args = cli.parse_args()
    compare(args.image.resolve(), args.work.resolve(), args.rounds, args.manifest)
