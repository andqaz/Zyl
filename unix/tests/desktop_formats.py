"""Проверяет форматы через тот же протокол, которым пользуются GTK и AppKit."""

import hashlib
import json
import subprocess
import tempfile
from pathlib import Path


def job(core, *args):
    """Держит stdin открытым, пока фоновая задача принимает команды интерфейса."""
    with subprocess.Popen([core, "desktop-job", *args], stdin=subprocess.PIPE) as child:
        child.stdin.write(b"\n")
        child.stdin.flush()
        if child.wait(timeout=90):
            raise RuntimeError(args)


def main():
    """Сверяет содержимое и хеш при полном и выборочном извлечении."""
    core = next(
        p
        for p in Path("build/unix-release").rglob("zyl")
        if p.is_file() and not p.is_symlink()
    ).resolve()
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        src = root / "source"
        src.mkdir()
        file = src / "Қазақша.txt"
        file.write_bytes("Архив\n".encode() * 99)
        digest = hashlib.sha256(file.read_bytes()).digest()
        (src / "other.txt").write_text("other")
        for ext in (
            "tar",
            "tar.gz",
            "tar.zst",
            "tar.xz",
            "tar.lz4",
            "tar.bz2",
            "gz",
            "xz",
            "zst",
            "bz2",
            "lz4",
            "cab",
            "iso",
            "dmg",
        ):
            single = ext in ("gz", "xz", "zst", "bz2", "lz4")
            image = root / ((file.name if single else "folder") + "." + ext)
            job(core, "pack", file if single else src, image)
            if single or ext.startswith("tar"):
                job(core, "test", image)
            catalog = json.loads(subprocess.check_output([core, "catalog", image]))
            name = next(
                row["Name"] for row in catalog if Path(row["Name"]).name == file.name
            )
            out = root / ("full-" + ext)
            job(core, "extract", image, out)
            assert hashlib.sha256((out / name).read_bytes()).digest() == digest
            if ext.startswith("tar") or single:
                dest = root / ("selected-" + ext)
                dest.mkdir()
                manifest = root / "selection.json"
                manifest.write_text(json.dumps([{"Name": name}]))
                job(core, "selection", image, dest, manifest)
                assert [
                    p.relative_to(dest).as_posix()
                    for p in dest.rglob("*")
                    if p.is_file()
                ] == [name]
                assert hashlib.sha256((dest / name).read_bytes()).digest() == digest
            print("OK", ext, flush=True)


if __name__ == "__main__":
    main()
