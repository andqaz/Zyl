"""Сравнение CLI Zyl, 7-Zip и Windows tar на одном дереве и одном потоке.

Время включает запуск и промежуточный TAR у 7-Zip. Проверка SHA-256 вне
таймера. Временные файлы создаются только в рабочем каталоге проекта.
"""

import hashlib
import json
import os
import random
import subprocess as sp
import tempfile
import time
from pathlib import Path

repo = Path(__file__).resolve().parents[1]
zyl = repo / "build/Zyl.Native/zyl.exe"
seven = Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
tar = Path(os.environ["SystemRoot"]) / "System32/tar.exe"
rar = repo / "build/rar/tools/Rar.exe"
tools = [zyl, seven, tar]
filters = {"gz": "-z", "xz": "-J", "bz2": "-j", "zst": "--zstd", "lz4": "--lz4"}
codecs = {"gz": "gzip", "bz2": "bzip2", "xz": "xz", "zst": "zstd", "lz4": "lz4"}
formats = [
    "zip",
    "7z",
    "cab",
    "iso",
    "dmg",
    "tar",
    *["tar." + s for s in filters],
    *filters,
    "rar",
    "wim",
    "img",
]
work = repo / "build/release-matrix"
work.mkdir(exist_ok=True)
rows = []


def manifest(folder):
    """Сверяет относительные имена, папки и содержимое всех файлов."""
    return {
        p.relative_to(folder).as_posix(): None
        if p.is_dir()
        else hashlib.sha256(p.read_bytes()).hexdigest()
        for p in folder.rglob("*")
    }


def run(cmd, cwd, output=None):
    """Выполняет одну стадию и сохраняет диагностическое сообщение при отказе."""
    with (output or Path(os.devnull)).open("wb") as out:
        result = sp.run(
            cmd, cwd=cwd, stdout=out, stderr=sp.PIPE, timeout=120, check=False
        )
    if result.returncode:
        raise ValueError(
            str(result.returncode)
            + " "
            + result.stderr.decode(
                "cp866" if cmd[0] == seven else "utf8", errors="replace"
            )[:180]
        )


def pack(tool, ext, arc, data, stream):
    """Создаёт архив, явно задавая фильтр для составных форматов."""
    single = ext in filters
    src = stream if single else data
    codec = ext.split(".")[-1]
    if tool == zyl:
        run([tool, "compress" if single else "pack", src, arc], arc.parent)
    elif tool == seven:
        args = [seven, "a", "-mx=1", "-bso0"]
        if ext.startswith("tar."):
            src = arc.parent / "payload.tar"
            run([seven, "a", "-ttar", src, "*"], data)
        run(
            [
                *args,
                "-t" + codecs.get(codec, ext),
                arc,
                src if codec in filters else "*",
            ],
            data,
        )
    else:
        fmt = "raw" if single else {"7z": "7zip", "zip": "zip"}.get(ext, "pax")
        flags = [filters[codec]] if codec in filters else []
        run([tar, "--format", fmt, *flags, "-cf", arc, stream if single else "."], data)


def extract(tool, ext, arc, dst):
    """Распаковывает до исходного дерева, включая внутренний TAR."""
    if ext in filters:
        if tool == zyl:
            run([tool, "decompress", arc, dst], arc.parent)
        else:
            run(
                [seven, "x", "-so", arc] if tool == seven else [tar, "-xOf", arc],
                arc.parent,
                dst,
            )
    elif tool == zyl:
        run([tool, "extract", arc, dst], arc.parent)
    elif tool == tar:
        dst.mkdir()
        run([tar, "-xf", arc, "-C", dst], arc.parent)
    else:
        if ext.startswith("tar."):
            inner = dst.parent / "inner.tar"
            run([seven, "x", "-so", arc], arc.parent, inner)
            arc = inner
        run([seven, "x", "-y", "-o" + str(dst), arc], arc.parent)


def measure(tool, ext, operation, action):
    """Регистрирует длительность только успешно завершённых команд."""
    row = {"tool": tool.stem, "ext": ext, "operation": operation}
    rows.append(row)
    try:
        start = time.perf_counter()
        action()
        row["ms"] = round(1000 * (time.perf_counter() - start), 3)
        return row
    except (ValueError, sp.TimeoutExpired) as exc:
        row["error"] = str(exc)
        return None


def compare(root, ext, data, stream, reference):
    """Проверяет обратное чтение каждого созданного архива и общий эталон."""
    source = root / ("input." + ext)
    if ext == "rar":
        run([rar, "a", "-r", "-idq", source, "*"], data)
    if ext == "img":
        iso = root / "image.iso"
        pack(zyl, "iso", iso, data, stream)
        iso.rename(source)
    if ext == "wim":
        run([seven, "a", "-twim", source, "*"], data)
    for iteration in range(3):
        order = tools[iteration:] + tools[:iteration]
        for tool in order:
            if ext in ("rar", "img", "wim") or (
                ext in ("cab", "iso", "dmg") and tool != zyl
            ):
                continue
            with tempfile.TemporaryDirectory(dir=root) as tmp:
                arc = Path(tmp) / ("archive." + ext)
                row = measure(
                    tool,
                    ext,
                    "pack",
                    lambda tool=tool, arc=arc: pack(tool, ext, arc, data, stream),
                )
                if not row:
                    continue
                row["size"] = arc.stat().st_size
                dest = arc.parent / "check"
                try:
                    extract(zyl, ext, arc, dest)
                    row["ok"] = (
                        dest.read_bytes() == reference
                        if ext in filters
                        else manifest(dest) == reference
                    )
                except ValueError as exc:
                    row["verify_error"] = str(exc)
                if iteration == 0 and tool == zyl:
                    arc.rename(source)
        if iteration == 0 and source.exists():
            catalog = sp.run(
                [zyl, "catalog", source], capture_output=True, check=False, timeout=60
            )
            rows.append(
                {
                    "ext": ext,
                    "tool": "zyl",
                    "operation": "catalog",
                    "ok": catalog.returncode == 0 and bool(json.loads(catalog.stdout)),
                }
            )
        if source.exists():
            for tool in order:
                with tempfile.TemporaryDirectory(dir=root) as tmp:
                    dst = Path(tmp) / "result"
                    row = measure(
                        tool,
                        ext,
                        "extract",
                        lambda tool=tool, dst=dst: extract(tool, ext, source, dst),
                    )
                    if row:
                        row["ok"] = (
                            dst.read_bytes() == reference
                            if ext in filters
                            else manifest(dst) == reference
                        )
    (work / "rows.json").write_text(json.dumps(rows, indent=2), encoding="utf8")
    print(
        ext,
        [
            (r["tool"], r["operation"], r.get("ok", ascii(r.get("error", ""))[:25]))
            for r in rows
            if r["ext"] == ext and not r.get("ok")
        ][:5],
        flush=True,
    )


def main():
    """Генерирует воспроизводимую смесь мелких и крупных файлов."""
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        root = Path(tmp)
        data = root / "files"
        stream = root / "payload.bin"
        rng = random.Random(20261212)
        with stream.open("wb") as f:
            for i in range(256):
                p = data / f"folder{i % 16:02}" / f"file{i:03}.bin"
                p.parent.mkdir(exist_ok=True, parents=True)
                size = [128, 2048, 16384, 65536, 131072][i % 5]
                block = (
                    rng.randbytes(size)
                    if i % 3 == 0
                    else (b"Zyl test document " + str(i).encode() + b"\n") * size
                )
                block = block[:size]
                p.write_bytes(block)
                f.write(block)
        print("bytes", stream.stat().st_size, flush=True)
        tree = manifest(data)
        blob = stream.read_bytes()
        for ext in formats:
            compare(root, ext, data, stream, blob if ext in filters else tree)


if __name__ == "__main__":
    main()
