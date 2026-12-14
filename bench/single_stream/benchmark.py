"""Измеряет отдельные кодеки на холодных копиях. Пик commit берётся у Windows
Job Object, включая дочерние процессы; SHA-256 проверяется за пределами таймера."""

import argparse
import ctypes as c
import hashlib
import json
import os
import random
import subprocess as sp
import tempfile
import time
from contextlib import ExitStack
from pathlib import Path

from cold_io import cold_copy

root = Path(__file__).resolve().parents[2]

base = root / "build/single-stream"
zyl = root / "build/Zyl.Native/zyl.exe"
seven = Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
git = Path(os.environ["ProgramFiles"]) / "Git/usr/bin"
tools = {
    "xz": git.parent.parent / "mingw64/bin/xz.exe",
    "gz": git / "gzip.exe",
    "bz2": git / "bzip2.exe",
    "zst": root / "build/tarzst-bench/tools/zstd-v1.6.0-win64/zstd.exe",
    "lz4": root / "build/tarlz4/cmake/lz4.exe",
}
types = {"gz": "gzip", "bz2": "bzip2", "xz": "xz", "zst": "zstd"}
K = c.WinDLL("kernel32", use_last_error=True)
N = c.WinDLL("ntdll")
H = c.c_void_p
for name, ret, args in [
    ("CreateJobObjectW", H, [H, H]),
    ("AssignProcessToJobObject", c.c_int, [H, H]),
    ("QueryInformationJobObject", c.c_int, [H, c.c_int, H, c.c_uint, H]),
    ("CloseHandle", c.c_int, [H]),
]:
    f = getattr(K, name)
    f.restype = ret
    f.argtypes = args
N.NtResumeProcess.argtypes = [H]
K.K32GetProcessMemoryInfo.argtypes = [H, H, c.c_uint]
K.K32GetProcessMemoryInfo.restype = c.c_int


def digest(p):
    """Считает контрольную сумму вне измеряемого интервала."""
    with p.open("rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def run(tool, ext, pack, source, target):
    """Измеряет время команды и пиковую память, сохраняя результат для проверки."""
    start = time.perf_counter()
    with ExitStack() as ctx:
        stdin = sp.DEVNULL
        stdout = sp.DEVNULL
        if tool == "Zyl":
            args = [zyl, "compress" if pack else "decompress", source, target]
        else:
            stdout = ctx.enter_context(target.open("xb"))
            if tool == "7-Zip":
                stdin = ctx.enter_context(source.open("rb"))
                args = [
                    seven,
                    "a" if pack else "x",
                    "-t" + types[ext],
                    "-si",
                    "-so",
                    "-an",
                    "-mmt=4",
                ] + (["-mx=1"] if pack else [])
            else:
                args = (
                    [tools[ext], "-c"]
                    + (["-1"] if pack else ["-d"])
                    + (["-q"] if ext in ("zst", "lz4") else [])
                )
        if tool not in ("7-Zip", "Zyl"):
            args.append(str(source))
        job = K.CreateJobObjectW(None, None)
        if not job:
            raise c.WinError(c.get_last_error())
        ctx.callback(K.CloseHandle, job)
        p = sp.Popen(args, stdin=stdin, stdout=stdout, stderr=sp.PIPE, creationflags=4)
        try:
            if not K.AssignProcessToJobObject(job, int(p._handle)):
                raise c.WinError(c.get_last_error())
            if N.NtResumeProcess(int(p._handle)):
                raise RuntimeError("resume")
            _, msg = p.communicate()
        finally:
            if p.poll() is None:
                p.kill()
                p.wait()
        if tool != "Zyl":
            stdout.close()
        duration = time.perf_counter() - start
        if p.returncode:
            raise RuntimeError((args, msg))
        # JOBOBJECT_EXTENDED_LIMIT_INFORMATION на x64 заканчивается PeakJobMemoryUsed.
        info = c.create_string_buffer(144)
        if not K.QueryInformationJobObject(job, 9, info, 144, None):
            raise c.WinError(c.get_last_error())
        process_info = c.create_string_buffer(72)
        c.c_uint.from_buffer(process_info).value = 72
        if not K.K32GetProcessMemoryInfo(int(p._handle), process_info, 72):
            raise c.WinError(c.get_last_error())
        return (
            duration,
            int.from_bytes(info.raw[-8:], "little"),
            int.from_bytes(process_info.raw[8:16], "little"),
        )


def main():
    """Готовит общий эталон и меняет порядок участников между повторами."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--input", type=Path, help="реальный исходный файл вместо тестового журнала"
    )
    parser.add_argument("--results", type=Path, default=base / "results.json")
    options = parser.parse_args()
    base.mkdir(parents=True, exist_ok=True)
    rows = []
    references = {}
    with tempfile.TemporaryDirectory(dir=base) as temp:
        d = Path(temp)
        log = d / "server.log"
        if options.input:
            log = options.input.resolve(strict=True)
        else:
            rng = random.Random(909)
            with log.open("wb") as f:
                for i in range(100000):
                    f.write(
                        f"2026-12-01T{i // 3600:02}:{i // 60 % 60:02}:{i % 60:02}Z INFO proxy GET /api/items/{rng.randrange(9000)} status=200 bytes={rng.randrange(90000)} client=10.0.{rng.randrange(16)}.{rng.randrange(255)}\n".encode()
                    )
        sha = digest(log)
        for ext in ("gz", "xz", "zst", "bz2", "lz4"):
            codec = tools[ext].stem if ext in tools else "7-Zip"
            ref = d / ("ref." + ext)
            run(codec, ext, True, log, ref)
            references[ext] = digest(ref)
            who = (
                ["Zyl"]
                + ([codec] if codec != "7-Zip" else [])
                + (["7-Zip"] if ext in types else [])
            )
            for r in range(8):
                for pack in (True, False):
                    order = who[r % len(who) :] + who[: r % len(who)]
                    if r % 2:
                        order.reverse()
                    for tool in order:
                        if pack and ext == "zst" and tool == "7-Zip":
                            continue
                        with tempfile.TemporaryDirectory(dir=d) as td:
                            wd = Path(td)
                            source = wd / ("input.log" if pack else "input." + ext)
                            out = wd / ("out." + ext if pack else "out.log")
                            cold_copy(log if pack else ref, source)
                            sec, peak, ws = run(tool, ext, pack, source, out)
                            check = out
                            if pack:
                                check = wd / "check.log"
                                run(codec, ext, False, out, check)
                            assert digest(check) == sha
                            rows.append(
                                {
                                    "format": ext,
                                    "action": "compress" if pack else "decompress",
                                    "tool": tool,
                                    "round": r + 1,
                                    "seconds": sec,
                                    "peak_commit_bytes": peak,
                                    "peak_working_set_bytes": ws,
                                    "output_bytes": out.stat().st_size,
                                }
                            )
            print(ext, "OK", flush=True)
            options.results.write_text(
                json.dumps(
                    {
                        "input_bytes": log.stat().st_size,
                        "sha256": sha,
                        "reference_sha256": references,
                        "rows": rows,
                    },
                    indent=2,
                )
            )


if __name__ == "__main__":
    main()
