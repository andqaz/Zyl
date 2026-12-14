"""Сверяет выборочную распаковку и диалог коллизий для двух зашифрованных форматов."""

import json
import os
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory


def check_selection(core, run):
    with TemporaryDirectory() as temp:
        root = Path(temp)
        src = root / "input"
        src.mkdir()
        for name in ["a.txt", "b.txt", "ignore.txt"]:
            (src / name).write_bytes(b"archived")
        manifest = root / "selection.json"
        manifest.write_text(json.dumps([{"Name": name} for name in ("a.txt", "b.txt")]))
        for fmt in ["zip", "7z"]:
            archive = root / ("sample." + fmt)
            run("pack", src, archive, password="pass")
            for action in ["ConflictSkip", "ConflictBoth", "ConflictReplace"]:
                dest = root / (fmt + action)
                dest.mkdir()
                for name in ["a.txt", "b.txt"]:
                    (dest / name).write_bytes(b"old")
                with subprocess.Popen(
                    [core, "desktop-job", "selection", archive, dest, manifest],
                    stdin=subprocess.PIPE,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    env={**os.environ, "ZYL_CONFLICT": "ConflictAsk"},
                ) as p:
                    p.stdin.write(b"pass\n")
                    p.stdin.flush()
                    conflicts = 0
                    for line in p.stdout:
                        if b"CONFLICT " in line:
                            conflicts += 1
                            p.stdin.write((action + " ALL\n").encode())
                            p.stdin.flush()
                    assert p.wait(20) == 0, p.stderr.read()
                    assert conflicts == 1
                assert not (dest / "ignore.txt").exists()
                for stem in ("a", "b"):
                    assert (dest / (stem + ".txt")).read_bytes() == (
                        b"archived" if action == "ConflictReplace" else b"old"
                    )
                    if action == "ConflictBoth":
                        assert (dest / (stem + " (2).txt")).read_bytes() == b"archived"
