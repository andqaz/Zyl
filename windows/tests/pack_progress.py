"""Проверяет обмен между Zyl.Progress и CLI при упаковке на Windows.

Подаёт байт разрешения через stdin, как при работе окна с заданием Win32.
Контролирует отказ до записи, завершение прогресса и чтение архива 7-Zip.
"""

import os
import random
import subprocess
import sys
import tempfile
from pathlib import Path


def _check(app, root):
    env = dict(os.environ, ZYL_WAIT_FOR_OWNER="1")
    seven = Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
    folder = root / "files"
    folder.mkdir()
    sample = folder / "payload.bin"
    sample.write_bytes(random.Random(16).randbytes(3 << 20))
    for ext in ("xz", "bz2", "zst", "7z", "tar.xz", "tar.bz2", "iso"):
        src = sample if ext in ("xz", "bz2", "zst") else folder
        dest = root / ("test." + ext)
        cmd = [app, "pack", "-progress", "-j", "0", "-level", "1", "--", src, dest]
        for allowed in (False, True):
            proc = subprocess.run(
                cmd, input=bytes([allowed]), capture_output=True, env=env, timeout=60
            )
            assert (proc.returncode == 0) == allowed, (ext, proc.stderr)
            assert dest.exists() == allowed
        values = [
            int(line.split()[1])
            for line in proc.stdout.splitlines()
            if line.startswith(b"PROGRESS ")
        ]
        assert values and values[-1] == 100 and sorted(values) == values, (ext, values)
        subprocess.run([seven, "t", "-bso0", dest], check=True, timeout=60)
        print(ext, "OK")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir="build") as tmp:
        _check(Path(sys.argv[1]).resolve() / "zyl.exe", Path(tmp).resolve())
