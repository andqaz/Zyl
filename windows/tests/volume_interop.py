"""Реальная двусторонняя проверка многотомных ZIP и 7z. Сверяет SHA-256
после распаковки через CLI, Zyl.Progress и установленный 7-Zip.
"""
from pathlib import Path
import hashlib
import random
import subprocess
import sys
import tempfile
import time
from progress_lifetime import _unlock


def _run(*args, fail=False):
    start = time.perf_counter()
    p = subprocess.run(args, capture_output=True, timeout=120)
    assert (p.returncode != 0) == fail, (p.returncode, p.stderr, p.stdout[-300:])
    return round(time.perf_counter() - start, 4)


def _manifest(folder):
    return {p.name: hashlib.sha256(p.read_bytes()).digest() for p in folder.iterdir()}


def _fallback(app, root):
    """Проверяет запрос пароля и последовательную сборку длинной серии."""
    data = random.Random(456).randbytes(2 << 20)
    sample = root / "sample.txt"
    for fmt in ("zip", "7z"):
        sample.write_bytes(data)
        path = root / ("locked." + fmt)
        subprocess.run([app / "zyl.exe", "pack", "-password", "-volume", "1", sample, path],
                       input=b"test\ntest\n", stdout=subprocess.DEVNULL, check=True, timeout=30)
        sample.unlink()
        _unlock(app, Path(str(path) + ".001"), data)
        if sample.exists():
            sample.unlink()
    sample.write_bytes(data)
    _run(app / "7z.exe", "a", "-tzip", "-v24k", root / "long.zip", sample)
    assert len(list(root.glob("long.zip.*"))) > 64
    _run(app / "zyl.exe", "extract", root / "long.zip.001", root / "long")
    assert (root / "long" / "sample.txt").read_bytes() == data
    assert not list(root.glob(".zyl-*"))
    print("OK >64 volumes", flush=True)


def _check(app, root):
    zyl = app / "zyl.exe"
    seven = Path("C:/Program Files/7-Zip/7z.exe")
    src = root / "input"
    src.mkdir()
    rng = random.Random(231)
    for i in range(16):
        (src / f"данные-{i}.bin").write_bytes(rng.randbytes(1 << 20) + b"zyl!" * (1 << 18))
    expected = _manifest(src)
    for fmt in ["zip", "7z"]:
        base = root / ("zyl." + fmt)
        other = root / ("seven." + fmt)
        first = Path(str(base) + ".001")
        packed = _run(zyl, "pack", "-volume", "4", src, base)
        parts = sorted(root.glob(base.name + ".*"))
        assert len(parts) == 5 and all(p.stat().st_size == 4 << 20 for p in parts[:-1])
        out = root / ("from-zyl-" + fmt)
        extracted = _run(seven, "x", "-o" + str(out), first)
        assert _manifest(out) == expected
        packed7 = _run(seven, "a", "-t" + fmt, "-v4m", other, str(src / "*"))
        dest = root / ("from-seven-" + fmt)
        extractedZ = _run(zyl, "extract", str(other) + ".002", dest)
        assert _manifest(dest) == expected
        print(fmt, "Zyl pack, 7z extract, 7z pack, Zyl extract", packed, extracted, packed7, extractedZ, flush=True)
        before = [p.read_bytes() for p in parts]
        _run(zyl, "pack", "-volume", "4", src, base, fail=True)
        assert before == [p.read_bytes() for p in parts]
        directory = root / ("progress-" + fmt)
        directory.mkdir()
        _run(app / "Zyl.Progress.exe", "extract", first, directory / "zyl")
        assert _manifest(directory / "zyl") == expected
        for i in [1, -1]:
            parts[i].unlink()
            _run(zyl, "extract", first, root / "bad", fail=True)
            assert not (root / "bad").exists()
            parts[i].write_bytes(before[i])
        parts[1].write_bytes(bytes(len(before[1])))
        _run(zyl, "extract", first, root / "bad", fail=True)
        assert not (root / "bad").exists() and not list(root.glob(".zyl-*"))
        print(fmt, "OK progress, SHA-256, collision, missing, truncated, corrupt", flush=True)
    _fallback(app, root)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir="build") as tmp:
        _check(Path(sys.argv[1]).resolve(), Path(tmp).resolve())
