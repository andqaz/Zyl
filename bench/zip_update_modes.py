"""Сравнивает обновления копий одного ZIP на Windows. Сценарии пишут только во
временную папку, сверяют результат и сохраняют измерения без имён личных файлов.
"""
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
import zipfile
import zlib


def catalog(path):
    """Считывает размеры и CRC всех записей, включая явные пустые каталоги."""
    with zipfile.ZipFile(path) as archive:
        files = archive.infolist()
        result = {f.filename: (f.file_size, f.CRC) for f in files}
        if len(result) != len(files) or any(f.flag_bits & 1 for f in files):
            raise ValueError("Expected an unencrypted ZIP with unique names")
        return result


def file_hash(path):
    """Сравнивает весь готовый ZIP между повторами одного сценария."""
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while block := stream.read(8 << 20):
            digest.update(block)
    return digest.hexdigest()


def run(source, report, rounds):
    build = Path(__file__).resolve().parents[1] / "build"
    checker = build / "desktop-win32/change-check.exe"
    binaries = build / "Zyl.Native"
    rows = {}
    archive_bytes = source.stat().st_size
    with tempfile.TemporaryDirectory(prefix="Zyl-update-bench-") as folder:
        work = Path(folder)
        base = work / "snapshot.zip"
        shutil.copyfile(source, base)
        expected = catalog(base)
        # Для строгого равенства результатов по одному удаляем и опустевший каталог.
        for parent in (name for name in expected if name.endswith("/") and not name.startswith(".git/")):
            members = [name for name in expected if name.startswith(parent) and name != parent]
            if len(members) == 2 and all(not n.endswith("/") for n in members):
                break
        else:
            raise ValueError("A directory containing exactly two files is required")
        dropped, edited = members
        added = parent + "zyl-benchmark-added.txt"
        if added in expected:
            raise ValueError("Benchmark member already exists")
        staging = work / "input"
        staging.mkdir()
        changes = {edited: b"replacement benchmark\n", added: b"new benchmark\n"}
        for name, data in changes.items():
            target = (staging / name).resolve()
            if not target.is_relative_to(staging):
                raise ValueError("Invalid staging path")
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        archive = work / "copy.zip"
        candidate = work / "candidate.zip"
        names_file = work / "names.txt"

        def update(names, model):
            # p1 сохраняет невыбранные записи; q0 удаляет выбранные без входного файла.
            # Для смешанного обновления на диске подготовлено полное конечное дерево выбранной папки.
            selection = [parent.rstrip("/")] if len(names) > 1 else names
            names_file.write_text("\n".join(selection) + "\n", encoding="utf-8")
            deleting = names == [dropped]
            policy = "-u!" if deleting else "-up1q0r2x2y2z2w2!"
            subprocess.run([binaries / "7z.exe", "d" if deleting else "u", "-tzip", "-mx=5", "-mmt=8",
                            "-spd", "-ssc", "-scsUTF-8", "-u-",
                            policy + str(candidate),
                            "-i@" + str(names_file), "--", archive],
                           cwd=staging, check=True, stdout=subprocess.DEVNULL)
            if catalog(candidate) != model:
                raise ValueError("Candidate verification failed")
            os.replace(candidate, archive)

        modes = ["single", "selection", "folder", "mixed-single", "mixed-batch"]
        for i in range(rounds):
            order = modes[i:] + modes[:i] if i % 2 == 0 else list(reversed(modes))
            for mode in order:
                shutil.copyfile(base, archive)
                model = expected.copy()
                writes = 0
                start = time.perf_counter()
                if mode.startswith("mixed"):
                    groups = [[dropped], [edited], [added]] if mode == "mixed-single" else [[dropped, edited, added]]
                    for group in groups:
                        for name in group:
                            if name == dropped:
                                del model[name]
                            else:
                                data = changes[name]
                                model[name] = len(data), zlib.crc32(data)
                        update(group, model)
                        writes += archive.stat().st_size
                else:
                    names = [*members, parent.rstrip("/")]
                    groups = [[name] for name in names] if mode == "single" else [names if mode == "selection" else names[-1:]]
                    for group in groups:
                        subprocess.run([checker, binaries, "delete", archive, "/", *group],
                                       input=b"\n", check=True, stdout=subprocess.DEVNULL)
                        writes += archive.stat().st_size
                    for name in [*members, parent]:
                        del model[name]
                seconds = time.perf_counter() - start
                if catalog(archive) != model:
                    raise ValueError("Final catalog differs")
                if mode.startswith("mixed"):
                    with zipfile.ZipFile(archive) as result:
                        if any(result.read(name) != data for name, data in changes.items()):
                            raise ValueError("Edited data differs")
                row = dict(round=i+1, seconds=round(seconds, 4), publications=len(groups),
                           total_output_bytes=writes, final_bytes=archive.stat().st_size,
                           sha256=file_hash(archive))
                rows.setdefault(mode, []).append(row)
                print(mode, i+1, round(seconds, 2), writes, flush=True)
                archive.unlink()
        if len({r["sha256"] for mode in modes[:3] for r in rows[mode]}) != 1:
            raise ValueError("Deletion modes produced different ZIP bytes")
        report.write_text(json.dumps(dict(input_bytes=archive_bytes, entries=len(expected),
                              median_seconds={k:statistics.median(r["seconds"] for r in v) for k,v in rows.items()},
                              measurements=rows), indent=2)+"\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--rounds", type=int, default=3)
    args = parser.parse_args()
    if args.rounds < 1 or args.report.exists():
        parser.error("Choose a fresh report path and at least one round")
    run(args.source.resolve(), args.report, args.rounds)
