"""Запускает реальную очередь WinUI в отдельном тестовом профиле внутри build.

Регистрирует память и дескрипторы процесса, контролирует завершение дочерних
процессов и сверяет результаты всех операций после остановки таймера.
"""

import hashlib
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import psutil

FORMATS = ("zip", "7z", "tar", "tar.gz", "tar.zst")
ROUNDS = 20


def hashes(folder):
    """Возвращает хеши выгруженных файлов с проверкой уникальности имён."""
    paths = [p for p in folder.rglob("*") if p.is_file()]
    assert len(paths) == 3, folder
    return {path.name: hashlib.sha256(path.read_bytes()).hexdigest() for path in paths}


def run(probe, root):
    """Запускает тестовую сборку и отслеживает только её дерево процессов."""
    original = root / "Original"
    original.mkdir()
    for name in ("Документ.txt", "Құжат.bin", "写真.csv"):
        (original / name).write_bytes(os.urandom(65536))
    expected = hashes(original)
    packed = root / "Packed"
    packed.mkdir()
    out = root / "Output"
    for i in range(ROUNDS):
        for ext in FORMATS:
            (out / f"{i}-{ext}").mkdir(parents=True)
    env = dict(
        os.environ,
        ZYL_ENDURANCE="1",
        ZYL_ASYNC_TEST=str(root),
        TEMP=str(root),
        TMP=str(root),
    )
    start = time.monotonic()
    child = subprocess.Popen([probe, "browse", original], env=env)
    seen = set()
    samples = []
    try:
        proc = psutil.Process(child.pid)
        while child.poll() is None:
            if time.monotonic() - start > 180:
                raise TimeoutError("WinUI queue")
            try:
                seen.update(proc.children(recursive=True))
                mem = proc.memory_info()
                samples.append((mem.peak_wset, mem.private, proc.num_handles()))
            except psutil.NoSuchProcess:
                break
            time.sleep(0.08)
        assert child.wait(timeout=5) == 0, child.returncode
    finally:
        if child.poll() is None:
            child.kill()
            child.wait(timeout=5)
    elapsed = time.monotonic() - start
    # Панель операций может закрыться на первом тике после истечения 5 секунд.
    _, alive = psutil.wait_procs(list(seen), timeout=12)
    shutdown = time.monotonic() - start - elapsed
    assert not alive, [p.pid for p in alive]
    archives = list(packed.iterdir())
    assert len(archives) == ROUNDS * len(FORMATS)
    for path in out.iterdir():
        assert hashes(path) == expected, path
    print(
        json.dumps(
            {
                "sha256": expected,
                "formats": FORMATS,
                "rounds": ROUNDS,
                "archives": len(archives),
                "bytes": sum(f.stat().st_size for f in archives),
                "files": 3 * len(archives),
                "seconds": round(elapsed, 3),
                "panelShutdownSeconds": round(shutdown, 3),
                "peakWorkingSet": max(s[0] for s in samples),
                "peakPrivate": max(s[1] for s in samples),
                "peakHandles": max(s[2] for s in samples),
                "observedChildren": len(seen),
                "remainingChildren": len(alive),
                "status": "PASS",
            }
        )
    )


if __name__ == "__main__":
    build = Path(__file__).resolve().parents[2] / "build"
    with tempfile.TemporaryDirectory(dir=build, prefix="winui-endurance-") as tmp:
        run(Path(sys.argv[1]).resolve(strict=True), Path(tmp))
