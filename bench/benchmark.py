"""Воспроизводимый стенд Windows. Замеряет упаковку и проверяет каждый результат независимой распаковкой."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import random
import shutil
import statistics
import subprocess
import tempfile
import time
import zipfile


def digest_tree(root):
    """Возвращает относительные пути и SHA-256 всех обычных файлов каталога."""
    return {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in root.rglob("*") if p.is_file()}


def make_corpora(base, go_src):
    """Создаёт плоские корпуса с гарантированно сжимаемым материалом в каждом файле."""
    rng = random.Random(71029)
    roots = [base / name for name in ("sources", "records", "mixed")]
    for root in roots:
        root.mkdir()
    sources, binary, mixed = roots
    paths = sorted((go_src / "net").rglob("*.go"))
    if len(paths)<16:
        raise ValueError("Недостаточно исходников Go")
    for i in range(16):
        (sources / f"net-{i}.txt").write_bytes(b"\n".join(p.read_bytes() for p in paths[i::16]))
    for i in range(8):
        (binary / f"data-{i}.bin").write_bytes(b"".join(
            rng.randbytes(3072) + bytes(1024) for _ in range(512)))
    shutil.copytree(sources, mixed, dirs_exist_ok=True)
    shutil.copytree(binary, mixed, dirs_exist_ok=True)
    large = base / "single"
    large.mkdir()
    (large / "stream.bin").write_bytes(b"".join(p.read_bytes() for p in sorted(mixed.iterdir())))
    roots.append(large)
    return roots


def main():
    """Запускает пять чередующихся раундов и сохраняет исходные замеры в JSON."""
    cli = argparse.ArgumentParser()
    cli.add_argument("--go-src", type=Path, required=True)
    cli.add_argument("--output", type=Path, required=True)
    args = cli.parse_args()
    exe = str(Path("build/zyl.exe").resolve())
    seven = str(Path(os.environ["ProgramFiles"]) / "7-Zip" / "7z.exe")
    configs = {
        "Zyl ZIP": (".zip", [exe, "pack", ".", "{out}"]),
        "Zyl ZIP serial": (".zip", [exe, "pack", "-j", "1", ".", "{out}"]),
        "Windows tar ZIP": (".zip", ["tar", "-acf", "{out}", "."]),
        "Windows Compress-Archive": (".zip", ["powershell", "-NoProfile", "-Command",
            "$ErrorActionPreference='Stop'; Import-Module (Join-Path $PSHOME "
            "'Modules/Microsoft.PowerShell.Archive/Microsoft.PowerShell.Archive.psd1'); "
            "Compress-Archive -CompressionLevel Fastest -Path * -DestinationPath $env:ZYL_BENCH_OUT"]),
        "Explorer ZIP folder": (".zip", ["powershell", "-NoProfile", "-ExecutionPolicy", "RemoteSigned",
            "-STA", "-File", str(Path("bench/shell-zip.ps1").resolve()), "{src}", "{out}"]),
        "7-Zip ZIP fast": (".zip", [seven, "a", "-tzip", "-mm=Deflate", "-mx=1", "{out}", "."]),
        "Zyl 7z": (".7z", [exe, "pack", ".", "{out}"]),
        "7-Zip 7z same profile": (".7z", [seven, "a", "-t7z", "-mx=1", "-m0=LZMA2:d=1m:fb=32:mf=hc4:a=0",
                                          "-mmt=8", "-ms=off", "-mf=off", "-snl", "-spd", "--", "{out}", "."]),
    }
    rows = []
    with tempfile.TemporaryDirectory() as td:
        base = Path(td)
        for source in make_corpora(base, args.go_src):
            expected = digest_tree(source)
            total = sum(p.stat().st_size for p in source.rglob("*") if p.is_file())
            zyl_hash = None
            for cycle in range(5):
                order = list(configs)
                random.Random(980 + cycle).shuffle(order)
                for name in order:
                    if name == "Explorer ZIP folder" and source.name != "single":
                        continue
                    suffix, template = configs[name]
                    out = base / (f"{source.name}-{cycle}-{order.index(name)}" + suffix)
                    command = [s.replace("{out}", str(out)).replace("{src}", str(source)) for s in template]
                    start = time.perf_counter()
                    proc = subprocess.run(command, cwd=source, stdout=subprocess.DEVNULL,
                                          env=dict(os.environ, ZYL_BENCH_OUT=str(out)))
                    elapsed = time.perf_counter() - start
                    if proc.returncode:
                        rows.append(dict(corpus=source.name, tool=name, trial=cycle+1, error=proc.returncode))
                        out.unlink(missing_ok=True)
                        continue
                    unpack = base / "unpack"
                    subprocess.run([seven, "x", str(out), "-o" + str(unpack)], check=True,
                                   stdout=subprocess.DEVNULL)
                    if digest_tree(unpack) != expected:
                        raise ValueError(f"Несовпадение SHA-256: {source.name}, {name}")
                    if suffix == ".zip":
                        with zipfile.ZipFile(out) as reader:
                            methods = {f.compress_type for f in reader.infolist() if not f.is_dir()}
                        if methods != {zipfile.ZIP_DEFLATED}:
                            raise ValueError(f"Метод не совпадает: {name}, {source.name}, {methods}")
                        method = "Deflate (8)"
                    else:
                        listing = subprocess.check_output([seven, "l", "-slt", "-ba", str(out)])
                        methods = {s.strip() for s in listing.splitlines() if s.startswith(b"Method = ")}
                        if not methods or any(not s.startswith(b"Method = LZMA2") for s in methods):
                            raise ValueError(f"Метод 7z не совпадает: {methods}")
                        method = sorted(s.decode("ascii") for s in methods)
                    if name in ("Zyl ZIP", "Zyl ZIP serial"):
                        digest = hashlib.sha256(out.read_bytes()).hexdigest()
                        if zyl_hash is not None and zyl_hash != digest:
                            raise ValueError("Последовательный и параллельный ZIP различаются")
                        zyl_hash = digest
                    rows.append(dict(corpus=source.name, files=len(expected), input_bytes=total,
                                     method=method, tool=name, trial=cycle+1, seconds=elapsed,
                                     archive_bytes=out.stat().st_size))
                    shutil.rmtree(unpack)
                    out.unlink()
            for name in configs:
                subset = [r for r in rows if r["corpus"] == source.name and r["tool"] == name and "error" not in r]
                if not subset:
                    continue
                print(source.name, name, round(statistics.median(r["seconds"] for r in subset), 4),
                      subset[-1]["archive_bytes"], flush=True)
    args.output.write_text(json.dumps(dict(platform=platform.platform(), results=rows), indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
