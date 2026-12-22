"""Проверяет границы словаря ZYL Solid64 и совместимость двух CLI.
Каждый тест создаёт собственное дерево в build и удаляет его после проверки.
"""
import json
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile
import time

from stress import sha

MIB = 1 << 20


def call(*args, reject=False, password=None):
    """Запускает CLI, отклоняет неожиданный код возврата, включая аварийный."""
    p = subprocess.run(args, input=password, capture_output=True, timeout=120)
    if p.returncode != int(reject):
        raise RuntimeError((args, p.returncode, p.stderr[-512:]))
    return p


def inspect_frames(path):
    """Проверяет, что есть реальные дальние ссылки и сброс словаря."""
    copies = far = 0
    with path.open("rb") as f:
        assert f.read(8)[5] == 13
        for index in range(128):
            n, size, tag = struct.unpack("<IIB", f.read(9))
            if not n:
                break
            data = f.read(size)
            if tag == 6:
                assert index % 64
                count = int.from_bytes(data[-2:], "little")
                for _, pos, length in struct.iter_unpack("<III", data[-3-count*12:-3]):
                    distance = (index % 64) * MIB - pos
                    assert 64 <= length <= distance
                    copies += 1
                    far = max(far, distance)
    assert index > 64 and far > 32 * MIB
    return dict(copies=copies, max_distance=far, frames=index)


def resume(cli, src, root, report):
    """Прерывает запись и проверяет отказ при несовместимом словаре."""
    target = root / "resume.zyl"
    partial = root / "resume.zyl.partial-rs" / "payload.zyl"
    args = [cli, "create", "--solid64", "--level", "5", "--verify"]
    with subprocess.Popen([*args, src, target]) as child:
        try:
            deadline = time.monotonic() + 45
            while time.monotonic() < deadline and child.poll() is None:
                if partial.exists() and partial.stat().st_size > 2 * MIB:
                    break
                time.sleep(.002)
        finally:
            if child.poll() is None:
                child.kill()
            child.wait()
    assert partial.exists() and not target.exists()
    with partial.open("r+b") as f:
        f.truncate(partial.stat().st_size - 13)
    call(cli, "create", "--solid", "--resume", src, target, reject=True)
    outcome = call(*args, "--resume", src, target)
    report["reused"] = int(outcome.stderr.split(b"REUSED ")[-1].split()[0])
    assert report["reused"] > 0 and not partial.parent.exists()
    call(cli, "test", target)
    assert call(cli, "cat", target, "data").stdout == (src / "data").read_bytes()


def check(base, cli, old):
    """Сверяет SHA-256 и выборки вокруг границ, в том числе из защищённых томов."""
    report = dict(engine=sha(cli), previous=sha(old), ok=False)
    try:
        with tempfile.TemporaryDirectory(dir=base) as temp:
            root = Path(temp)
            src = root / "src"
            src.mkdir()
            rng = random.Random(1300)
            seed = rng.randbytes(MIB)
            with (src / "data").open("wb") as f:
                for i in range(68):
                    f.write(seed if i in (0, 52, 64, 67) else rng.randbytes(MIB) if i < 5 else bytes(MIB))
            report["source"] = sha(src / "data")
            path = root / "data.zyl"
            call(cli, "pack", "--solid64", "-verify", src, path)
            report.update(inspect_frames(path))
            call(old, "test", path, reject=True)
            compat = root / "classic.zyl"
            call(cli, "classic", path, compat)
            call(old, "test", compat)
            call(old, "extract", compat, root / "old")
            assert sha(root / "old/data") == report["source"]
            for i in (1, 52, 53, 64, 67):
                offset = i * MIB - 101
                with (src / "data").open("rb") as f:
                    f.seek(offset)
                    assert call(cli, "cat", path, "data", str(offset), "4096").stdout == f.read(4096)
            report["ranges"] = 5
            protected = root / "locked.zyl"
            key = b"test-only\n"
            call(cli, "create", "--solid64", "--password-stdin", "--volume", "2MiB",
                 "--parity", "2", "--verify", src, protected, password=key)
            first = root / "locked.zyl.001"
            assert (root / "locked.zyl.002").exists() and (root / "locked.zyl.rec").exists()
            call(cli, "extract", "--password-stdin", first, root / "bad", password=b"wrong\n", reject=True)
            call(cli, "extract", "--password-stdin", first, root / "out", password=key)
            assert sha(root / "out/data") == report["source"]
            report["protected_split"] = True
            with path.open("r+b") as f:
                f.seek(512)
                value = f.read(1)[0]
                f.seek(512)
                f.write(bytes([value ^ 1]))
            call(cli, "test", path, reject=True)
            report["corruption_rejected"] = True
            resume(cli, src, root, report)
            report["ok"] = True
    except Exception as e:
        report["failure"] = str(e)
        raise
    finally:
        (base / "solid-checks.json").write_text(json.dumps(report, indent=2), encoding="utf8")


if __name__ == "__main__":
    check(*(Path(p).resolve(strict=True) for p in sys.argv[1:]))
