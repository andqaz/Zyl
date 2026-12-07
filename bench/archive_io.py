"""Измерение добавления, распаковки и стоимости отдельного копирования дерева на целевом томе."""
import hashlib
import json
import os
from pathlib import Path
import random
import shutil
import statistics
import subprocess
import tempfile
import time


def manifest(path):
    """Возвращает SHA-256 файлов с путями относительно корня."""
    return {p.relative_to(path).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in path.rglob("*") if p.is_file()}


def main():
    """Сравнивает режимы на одном наборе, проверяя каждый результат вне замера."""
    build = Path("build").resolve()
    cli = build / "zyl.exe"
    seven = Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
    sdk = Path(os.environ["LOCALAPPDATA"]) / "ZylToolchain/go"
    code = b"\n".join(p.read_bytes() for p in sorted((sdk / "src/net").rglob("*.go")))
    binaries = b"".join(p.read_bytes() for p in sorted((sdk / "bin").glob("*.exe")))
    mib = 1 << 20
    rows = []
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        root = Path(tmp)
        initial, extra = root/"start", root/"extra"
        for i in range(32):
            directory = (initial if i < 8 else extra) / f"group-{i%4}"
            directory.mkdir(parents=True, exist_ok=True)
            a = i*65537 % (len(code)-2*mib)
            b = i*262139 % (len(binaries)-4*mib)
            (directory / f"part-{i}.bin").write_bytes(code[a:a+2*mib]*2 + binaries[b:b+4*mib])
        expected = manifest(initial) | manifest(extra)
        for fmt in ("zip", "7z"):
            original = root/("original."+fmt)
            subprocess.run([cli,"pack",initial,original],check=True,stdout=subprocess.DEVNULL)
            fixture = root/("fixture."+fmt)
            subprocess.run([cli,"add",original,extra,fixture],check=True,stdout=subprocess.DEVNULL)
            for trial in range(3):
                modes = ["add-1","add-8","extract-1","extract-8","extract-copy","native-8"]
                random.Random(531+trial).shuffle(modes)
                for mode in modes:
                    out = root/"destination"
                    archive = root/("updated."+fmt)
                    stage = root/"simulated-temp"
                    cmd = [cli,"extract","-j","8",fixture,out]
                    if mode.startswith("add"):
                        cmd = [cli,"add","-j",mode[-1],original,extra,archive]
                    elif mode == "native-8":
                        cmd = [seven,"x","-mmt=8","-o"+str(out),fixture]
                    elif mode == "extract-1":
                        cmd[3] = "1"
                    elif mode == "extract-copy":
                        cmd[-1] = stage
                    start = time.perf_counter()
                    subprocess.run(cmd,check=True,stdout=subprocess.DEVNULL)
                    copy_seconds = 0.0
                    if mode == "extract-copy":
                        copy_start = time.perf_counter()
                        shutil.copytree(stage,out)
                        copy_seconds = time.perf_counter() - copy_start
                    seconds = time.perf_counter()-start
                    if mode.startswith("add"):
                        subprocess.run([seven,"x","-o"+str(out),archive],check=True,stdout=subprocess.DEVNULL)
                    if manifest(out) != expected:
                        raise ValueError(f"Некорректный результат {fmt}/{mode}")
                    size = (archive if mode.startswith("add") else fixture).stat().st_size
                    rows.append(dict(format=fmt,mode=mode,trial=trial+1,seconds=seconds,
                                     copy_seconds=copy_seconds,archive_bytes=size))
                    shutil.rmtree(out)
                    if stage.exists():
                        shutil.rmtree(stage)
                    archive.unlink(missing_ok=True)
                print(fmt,trial+1,"/ 3",flush=True)
            for mode in sorted(set(row["mode"] for row in rows)):
                times = [row["seconds"] for row in rows if row["format"]==fmt and row["mode"]==mode]
                print(fmt,mode,round(statistics.median(times),3),flush=True)
    Path("bench/archive-io-results.json").write_text(json.dumps(rows,indent=2),encoding="utf-8")


if __name__ == "__main__":
    main()
