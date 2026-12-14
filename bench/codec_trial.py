"""Сравнение старого Zyl, нового Zyl и 7-Zip на одних данных и общем архиве для чтения."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import statistics
import subprocess
import tempfile
import time


def make_fixture(folder):
    """Создаёт дерево 128 МиБ с восемью группами по четыре одинаковых файла."""
    sdk = Path(os.environ["LOCALAPPDATA"]) / "ZylToolchain/go"
    code = b"\n".join(p.read_bytes() for p in sorted((sdk / "src/net").rglob("*.go")))
    binary = (sdk / "bin/go.exe").read_bytes()
    mib = 1 << 20
    folder.mkdir()
    for i in range(64):
        k = i // 4 if i < 32 else i
        a = k * 13713 % (len(code) - mib)
        b = k * 23713 % (len(binary) - mib)
        path = folder / f"module-{i:02}.bin"
        path.write_bytes(code[a:a+mib] + binary[b:b+mib])
        os.utime(path, (1700000000, 1700000000))


def hashes(folder):
    return {p.relative_to(folder): hashlib.sha256(p.read_bytes()).digest()
            for p in folder.rglob("*") if p.is_file()}


def run(args, cwd):
    start = time.perf_counter()
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL, cwd=cwd)
    return time.perf_counter() - start


def measure(cli, seven, fmt, fixture, root, source, expected, stock):
    archive = root / ("test." + fmt)
    out = root / "out"
    if stock:
        method = (["-mm=Deflate"] if fmt == "zip" else
                  ["-m0=LZMA2:d=1m:fb=32:mf=hc4:a=0", "-ms=off", "-mf=off"])
        pack = [seven, "a", "-t" + fmt, "-mx=1", "-mmt=8", *method, archive, "."]
        extract = [seven, "x", "-mmt=8", "-o" + str(out), fixture]
    else:
        pack = [cli, "pack", "-level", "1", "-j", "8", source, archive]
        extract = [cli, "extract", "-j", "8", fixture, out]
    seconds = run(pack, source)
    size = archive.stat().st_size
    run([seven, "x", "-o" + str(out), archive], source)
    if hashes(out) != expected:
        raise ValueError(f"Ошибка проверки созданного архива {archive}")
    shutil.rmtree(out)
    unpack_seconds = run(extract, source)
    if hashes(out) != expected:
        raise ValueError(f"Ошибка проверки распаковки {fixture}")
    shutil.rmtree(out)
    archive.unlink()
    return dict(pack=seconds, extract=unpack_seconds, size=size)


def main():
    """Принимает пути к двум сборкам с их кодеками и сохраняет все отдельные измерения."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--previous", required=True, type=Path)
    parser.add_argument("--current", required=True, type=Path)
    parser.add_argument("--seven", type=Path, default=Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe")
    parser.add_argument("--input", type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    binaries = {"old": args.previous.resolve(), "new": args.current.resolve(), "7zip": args.seven.resolve()}
    labels = list(binaries)
    rows = {label: [] for label in labels}
    with tempfile.TemporaryDirectory(dir=Path("build").resolve()) as workspace:
        root = Path(workspace)
        source = args.input.resolve() if args.input else root / "input"
        if not args.input:
            make_fixture(source)
        if root.is_relative_to(source):
            raise ValueError("Рабочий каталог стенда должен находиться вне входного дерева")
        expected = hashes(source)
        for fmt in ("zip", "7z"):
            fixture = root / ("fixture." + fmt)
            run([binaries["old"], "pack", "-level", "1", "-j", "8", source, fixture], source)
            for trial in range(3):
                for label in labels[trial:] + labels[:trial]:
                    result = measure(binaries[label], binaries["7zip"], fmt, fixture, root,
                                     source, expected, label == "7zip")
                    rows[label].append(dict(format=fmt, trial=trial+1, **result))
            for label in labels:
                sample = rows[label][-3:]
                print(label, fmt, [round(statistics.median(r[k] for r in sample), 4)
                                   for k in ("pack", "extract", "size")], flush=True)
    args.output.write_text(json.dumps(rows, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
