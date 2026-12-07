"""Сравнение полного пути Zyl pack с исходным и установленным 7-Zip при идентичном профиле LZMA2."""
import argparse
import hashlib
import itertools
import json
import os
from pathlib import Path
import shutil
import statistics
import subprocess
import tempfile
import time

PROFILE = ["a", "-t7z", "-mx=1", "-m0=LZMA2:d=1m:fb=32:mf=hc4:a=0",
           "-mmt=8", "-ms=off", "-mf=off", "-snl", "-spd"]
BUILD = Path("build").resolve()


def digest(path):
    """Вычисляет SHA-256 потоком, в том числе для файлов крупнее доступной памяти."""
    h = hashlib.sha256()
    with path.open("rb") as stream:
        while block := stream.read(1 << 20):
            h.update(block)
    return h.hexdigest()


def datasets(root, go):
    """Создаёт образ 1 ГиБ, дерево 512 МиБ и контрольную папку с настоящими инструментами Go."""
    tools = root / "go-tools"
    for folder in ("bin", "pkg/tool/windows_amd64"):
        shutil.copytree(go / folder, tools / folder)
    binaries = b"".join(p.read_bytes() for p in sorted(tools.rglob("*.exe")))
    text = b"\n".join(p.read_bytes() for p in sorted((go / "src/net").rglob("*.go")))
    if len(binaries) < 1 << 20 or len(text) < 1 << 20:
        raise ValueError("Неполный Go SDK")
    image = root / "image.bin"
    with image.open("wb") as f:
        for i in range(256):
            offset = (i * 104729) % (len(binaries) - (1 << 20))
            f.write(binaries[offset:offset+(1 << 20)])
            f.write(bytes(3 << 20))
    folder = root / "tree"
    for i in range(128):
        group = folder / f"group-{i % 16:02d}"
        group.mkdir(parents=True, exist_ok=True)
        offset = (i * 65537) % (len(text) - (1 << 20))
        binary_offset = (i * 65539) % (len(binaries) - (1 << 20))
        with (group / f"segment-{i:03d}.bin").open("wb") as f:
            f.write(text[offset:offset+(1 << 20)])
            f.write(binaries[binary_offset:binary_offset+(1 << 20)])
            f.write(bytes([i]) * (2 << 20))
    empty_extents = root / "empty-extents.bin"
    with empty_extents.open("wb") as f:
        f.write(binaries[:64 << 20])
        for _ in range(15):
            f.write(bytes(64 << 20))
    return (image, empty_extents, folder, tools)


def manifest(path):
    """Отображает относительные имена обычных файлов в контрольные суммы."""
    if path.is_file():
        return {path.name: digest(path)}
    return {p.relative_to(path).as_posix(): digest(p) for p in path.rglob("*") if p.is_file()}


def large_datasets(root, go):
    """Создаёт файл через границу 4 ГиБ и вложенный каталог на 2 ГиБ из исходников и бинарных данных."""
    mib = 1 << 20
    binary = b"".join(p.read_bytes() for p in sorted((go / "pkg/tool/windows_amd64").glob("*.exe")))
    text = b"\n".join(p.read_bytes() for p in sorted((go / "src/net").rglob("*.go")))
    if len(binary) <= 16*mib or len(text) < 4*mib:
        raise ValueError("Недостаточно данных в Go SDK")
    image = root / "large-image.bin"
    blank_extent = bytes(48*mib)
    with image.open("wb") as f:
        for i in range(80):
            offset = i * 1126481 % (len(binary) - 16*mib)
            f.write(binary[offset:offset+16*mib])
            f.write(blank_extent)
    folder = root / "large-tree"
    for i in range(64):
        group = folder / f"group-{i%8}" / f"set-{i%3}"
        group.mkdir(parents=True, exist_ok=True)
        offset = i * 1441031 % (len(binary) - 8*mib)
        start = i * 17389 % (len(text) - 4*mib)
        with (group / f"segment-{i:03}.bin").open("wb") as f:
            f.write(binary[offset:offset+8*mib])
            f.write(text[start:start+4*mib] * 2)
            f.write(bytes([i]) * (16*mib))
    return image, folder


def main():
    """Чередует программы, проверяет каждую распаковку и сохраняет исходные длительности."""
    parser = argparse.ArgumentParser()
    parser.add_argument("--go", type=Path, required=True)
    parser.add_argument("--rounds", type=int, default=6)
    parser.add_argument("--multi-gib", action="store_true")
    parser.add_argument("--output", type=Path, default=Path("bench/lzma2-results.json"))
    args = parser.parse_args()
    stock = Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
    baseline = BUILD / "baseline-7zr.exe"
    native = BUILD / "zyl-7zr.exe"
    client = BUILD / "zyl.exe"
    for exe in (stock, baseline, native, client):
        if not exe.is_file():
            raise FileNotFoundError(exe)
    report = dict(profile=PROFILE, binaries={str(p.name):digest(p) for p in (stock,baseline,native,client)},
                  commit="d3296e39e1f1f92c7b41c0c3848e65640428d42d", runs=[])
    with tempfile.TemporaryDirectory(dir=BUILD) as td:
        root = Path(td)
        generate = large_datasets if args.multi_gib else datasets
        for data in generate(root, args.go):
            original = manifest(data)
            input_size = data.stat().st_size if data.is_file() else sum(
                (data / member).stat().st_size for member in original)
            out = root / "result.7z"
            member = "." if data.is_dir() else "." + os.sep + data.name
            cwd = data if data.is_dir() else data.parent
            commands = {
                "Zyl": [client, "pack", data, out],
                "7-Zip source": [baseline, *PROFILE, "--", out, member],
                "7-Zip installed": [stock, *PROFILE, "--", out, member],
            }
            reference = None
            orders = list(itertools.permutations(commands))
            if args.rounds == 3:
                names = list(commands)
                orders = [names[i:] + names[:i] for i in range(3)]
            for trial in range(args.rounds):
                for engine in orders[trial % len(orders)]:
                    start = time.perf_counter()
                    subprocess.run(commands[engine], cwd=cwd, stdout=subprocess.DEVNULL, check=True)
                    seconds = time.perf_counter() - start
                    archive_hash = digest(out)
                    if reference and archive_hash != reference:
                        raise ValueError(f"Архивы различаются: {data.name}, {engine}")
                    reference = archive_hash
                    listing = subprocess.check_output([stock, "l", "-slt", "-ba", out])
                    methods = [line.strip() for line in listing.splitlines() if line.startswith(b"Method = ")]
                    actual = [m for m in methods if m != b"Method ="]
                    if len(actual) != len(original) or any(not m.startswith(b"Method = LZMA2") for m in actual):
                        raise ValueError(f"Неожиданный метод {set(methods)}")
                    unpack = root / "unpack"
                    subprocess.run([stock, "x", out, "-o" + str(unpack)], stdout=subprocess.DEVNULL, check=True)
                    if manifest(unpack) != original:
                        raise ValueError("Восстановленные файлы различаются")
                    row = dict(corpus=data.name, input_bytes=input_size, files=len(original), engine=engine,
                               trial=trial+1, seconds=seconds, archive_bytes=out.stat().st_size,
                               archive_sha256=archive_hash)
                    report["runs"].append(row)
                    args.output.write_text(json.dumps(report, indent=2), encoding="utf-8")
                    shutil.rmtree(unpack)
                    out.unlink()
                print(data.name, trial+1, {r["engine"]:round(r["seconds"],3) for r in report["runs"][-3:]}, flush=True)
            for engine in commands:
                values = [r["seconds"] for r in report["runs"] if r["engine"] == engine and r["corpus"] == data.name]
                print(engine, statistics.median(values), flush=True)


if __name__ == "__main__":
    main()
