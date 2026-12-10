"""Проверяет установленное ядро, целостность данных и отмену через протокол GUI."""

import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from unittest.mock import patch

from batch_jobs import check_batch
from compatibility_jobs import check_compatibility
from input_jobs import check_inputs
from selection_jobs import check_selection

core = Path(sys.argv[1]).resolve()


def run_job(*args, password="", success=True):
    with tempfile.TemporaryFile() as out, tempfile.TemporaryFile() as err:
        p = subprocess.Popen(
            [core, "desktop-job", *args], stdin=subprocess.PIPE, stdout=out, stderr=err
        )
        try:
            p.stdin.write((password + "\n").encode())
            p.stdin.flush()
            code = p.wait(timeout=90)
            err.seek(0)
            assert (code == 0) == success, (args, code, err.read())
            out.seek(0)
            return out.read()
        finally:
            p.stdin.close()
            if p.poll() is None:
                p.wait(10)


with tempfile.TemporaryDirectory() as td:
    base = Path(td)
    src = base / "source"
    src.mkdir()
    name = "Құжат_日本/Отчёт.txt"
    (src / name).parent.mkdir()
    (src / name).write_bytes(b"Zyl portable\n" * 300)
    for fmt in ["zip", "7z"]:
        for secret in ["", "test-42"]:
            archive = base / f"archive-{bool(secret)}.{fmt}"
            run_job("pack", src, archive, password=secret)
            rows = json.loads(run_job("catalog", archive, password=secret))
            assert name in {entry["Name"].replace("\\", "/") for entry in rows}
            run_job("test", archive, password=secret)
            saved = base / f"member-{fmt}-{bool(secret)}"
            run_job("save-entry", archive, saved, name, password=secret)
            assert saved.read_bytes() == (src / name).read_bytes()
            dest = base / f"out-{fmt}-{bool(secret)}"
            dest.mkdir()
            run_job("extract", archive, dest / "archive", password=secret)
            assert (dest / Path(name).name).read_bytes() == (src / name).read_bytes()
            before = archive.read_bytes()
            run_job("pack", src, archive, password=secret, success=False)
            assert archive.read_bytes() == before
    # Имя папки распаковки совпадает с уже скачанным пакетом.
    package = base / "Zyl-1.2.6-linux-amd64.deb"
    package.write_bytes(b"archived package")
    archive = base / (package.name + ".zip")
    run_job("pack", package, archive)
    package.unlink()
    run_job("extract", archive, package)
    assert package.read_bytes() == b"archived package"
    package.write_bytes(b"existing package")
    with patch.dict(os.environ, {"ZYL_CONFLICT": "ConflictBoth"}):
        run_job("extract", archive, package)
    assert package.read_bytes() == b"existing package"
    assert package.with_stem(package.stem + " (2)").read_bytes() == b"archived package"
    assert not package.with_suffix("").exists()
    with (src / "large.bin").open("wb") as file:
        file.truncate(256 << 20)
    target = base / "cancel.zip"
    p = subprocess.Popen(
        [core, "desktop-job", "pack", src, target],
        stdin=subprocess.PIPE,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    p.stdin.write(b"\n")
    p.stdin.flush()
    for _ in range(200):
        if list(base.glob(".zyl-job-*")):
            break
        time.sleep(0.005)
    p.stdin.close()
    assert (
        p.wait(timeout=15) != 0
        and not target.exists()
        and not list(base.glob(".zyl-job-*"))
    )
print("ZIP, 7z, encrypted catalog/extraction, Unicode, collision and cancellation OK")


check_batch(core, run_job)


check_selection(core, run_job)


check_compatibility(core, run_job)


check_inputs(core, run_job)
