"""Сравнивает обработку ISO и DMG на холодных копиях. Пик commit дерева
процессов берётся из Job Object, SHA-256 сверяется после остановки таймера."""

import argparse
import ctypes as c
import hashlib
import json
import os
import subprocess as sp
import sys
import tempfile
import time
from pathlib import Path

repo = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(repo / "bench/single_stream"))
from benchmark import K, N, cold_copy, seven, zyl


def measure(args, memory=None):
    start = time.perf_counter()
    job = K.CreateJobObjectW(None, None)
    if not job:
        raise c.WinError(c.get_last_error())
    try:
        proc = sp.Popen(list(map(str, args)), stdout=sp.DEVNULL, creationflags=4)
        try:
            if not K.AssignProcessToJobObject(job, int(proc._handle)):
                raise c.WinError(c.get_last_error())
            if N.NtResumeProcess(int(proc._handle)):
                raise RuntimeError("NtResumeProcess")
            if proc.wait():
                raise RuntimeError(args)
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
        seconds = time.perf_counter() - start
        counters = c.create_string_buffer(144)
        if not K.QueryInformationJobObject(job, 9, counters, 144, None):
            raise c.WinError(c.get_last_error())
        if memory is not None:
            # В x64 PROCESS_MEMORY_COUNTERS после двух DWORD идёт PeakWorkingSetSize.
            info = c.create_string_buffer(72)
            if not K.K32GetProcessMemoryInfo(int(proc._handle), info, len(info)):
                raise c.WinError(c.get_last_error())
            memory["peak_working_set"] = int.from_bytes(info.raw[8:16], "little")
        return seconds, int.from_bytes(counters.raw[-8:], "little")
    finally:
        K.CloseHandle(job)


def manifest(folder):
    return {
        p.relative_to(folder).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
        for p in folder.rglob("*")
        if p.is_file()
    }


def storage(command, image):
    return sp.check_output(
        [
            "powershell",
            "-NoProfile",
            "-NonInteractive",
            "-Command",
            "$ErrorActionPreference='Stop';" + command,
        ],
        env={**os.environ, "ZYL_BENCH_IMAGE": str(image)},
        text=True,
    ).strip()


def creation(source, work, expected, ext, writer, pair):
    """Измеряет создание на свежей копии дерева и сверяет результат в 7-Zip."""
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        folder = Path(tmp)
        src = folder / "input"
        src.mkdir()
        for p in source.rglob("*"):
            dest = src / p.relative_to(source)
            if p.is_dir():
                dest.mkdir(exist_ok=True)
            else:
                cold_copy(p, dest)
        out = folder / ("fixture." + ext)
        args = (
            [zyl, "pack", src, out]
            if writer == "Zyl"
            else [
                Path(os.environ["SystemRoot"]) / "System32/tar.exe",
                "--format",
                "iso9660",
                "--options",
                "iso9660:iso-level=3,iso9660:joliet=long",
                "-cf",
                out,
                "-C",
                src,
                ".",
            ]
        )
        if writer == "IMAPI2":
            args = [work.parent / "imapi-create.exe", src, out]
        memory = {}
        t, mem = measure(args, memory)
        verify = folder / "verify"
        sp.run(
            [seven, "x", "-y", "-o" + str(verify), out],
            check=True,
            stdout=sp.DEVNULL,
        )
        if manifest(verify) != expected:
            raise ValueError("creation SHA-256")
        row = {
            "op": "pack",
            "ext": ext,
            "tool": writer,
            "pair": pair,
            "seconds": t,
            "peak_commit": mem,
            **memory,
            "bytes": out.stat().st_size,
            "verified": len(expected),
        }
        return row


def run(source, work, rounds):
    expected = manifest(source)
    print("files", len(expected), flush=True)
    results = work / "results.jsonl"
    with results.open("x", encoding="utf-8") as log:
        for ext in ["iso", "dmg"]:
            image = work / ("fixture." + ext)
            sp.run([zyl, "pack", source, image], check=True)
            methods = ["Zyl", "7-Zip"] + (["Windows Shell"] if ext == "iso" else [])
            for i in range(rounds):
                for tool in methods[i % len(methods) :] + methods[: i % len(methods)]:
                    with tempfile.TemporaryDirectory(dir=work) as tmp:
                        folder = Path(tmp)
                        archive = folder / image.name
                        out = folder / "output"
                        cold_copy(image, archive)
                        mount_seconds = None
                        if tool == "Windows Shell":
                            out.mkdir()
                            start = time.perf_counter()
                            letter = storage(
                                "(Mount-DiskImage -ImagePath $env:ZYL_BENCH_IMAGE -PassThru | Get-Volume).DriveLetter",
                                archive,
                            )
                            try:
                                mount_seconds = time.perf_counter() - start
                                t, mem = measure(
                                    [work.parent / "shell-copy.exe", letter + ":", out]
                                )
                            finally:
                                storage(
                                    "Dismount-DiskImage -ImagePath $env:ZYL_BENCH_IMAGE | Out-Null",
                                    archive,
                                )
                        else:
                            args = (
                                [zyl, "extract", archive, out]
                                if tool == "Zyl"
                                else [seven, "x", "-y", "-o" + str(out), archive]
                            )
                            t, mem = measure(args)
                        if manifest(out) != expected:
                            raise ValueError((tool, ext, "SHA-256"))
                        row = {
                            "op": "extract",
                            "ext": ext,
                            "tool": tool,
                            "pair": i + 1,
                            "seconds": t,
                            "peak_commit": mem,
                            "mount_seconds": mount_seconds,
                            "verified": len(expected),
                            "bytes": image.stat().st_size,
                        }
                        print(row, flush=True)
                        print(json.dumps(row), file=log, flush=True)
                writers = ["Zyl", "bsdtar"] if ext == "iso" else ["Zyl"]
                for writer in writers if i % 2 == 0 else reversed(writers):
                    row = creation(source, work, expected, ext, writer, i + 1)
                    print(row, flush=True)
                    print(json.dumps(row), file=log, flush=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("source", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--rounds", type=int, default=8)
    modes = cli.add_mutually_exclusive_group()
    modes.add_argument(
        "--iso-create", action="store_true", help="сравнить создание ISO с bsdtar"
    )
    modes.add_argument(
        "--imapi", action="store_true", help="сравнить создание ISO с Windows IMAPI2"
    )
    args = cli.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    if args.imapi or args.iso_create:
        writers = ["Zyl", "IMAPI2" if args.imapi else "bsdtar"]
        source, work = args.source.resolve(), args.output.resolve()
        expected = manifest(source)
        with (work / "results.jsonl").open("x") as log:
            for i in range(args.rounds):
                for tool in writers if i % 2 == 0 else reversed(writers):
                    row = creation(source, work, expected, "iso", tool, i + 1)
                    print(json.dumps(row), flush=True)
                    print(json.dumps(row), file=log, flush=True)
    else:
        run(args.source.resolve(), args.output.resolve(), args.rounds)
