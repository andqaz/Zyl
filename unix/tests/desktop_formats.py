"""Проверяет форматы через тот же протокол, которым пользуются GTK и AppKit."""

import hashlib
import json
import os
import plistlib
import subprocess
import sys
import tempfile
from pathlib import Path
from xml.etree import ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "shared"))
from file_formats import formats


def check_mac_icon(asset):
    """Проверяет, что AppKit получит ICNS со всеми размерами, без одноимённого PNG."""
    assert not asset.with_suffix(".png").exists(), asset
    data = asset.read_bytes()
    assert data[:4] == b"icns" and int.from_bytes(data[4:8], "big") == len(data), asset
    offset = 8
    chunks = set()
    while offset < len(data):
        size = int.from_bytes(data[offset + 4:offset + 8], "big")
        assert 8 < size <= len(data) - offset, asset
        chunks.add(data[offset:offset + 4])
        offset += size
    # iconutil использует ic04/05, а у PNG того же размера теги icp4/5.
    assert chunks & {b"ic04", b"icp4"} and chunks & {b"ic05", b"icp5"}, asset
    required = {b"ic07", b"ic08", b"ic09", b"ic10", b"ic11", b"ic12", b"ic13", b"ic14"}
    assert required <= chunks, (asset, required - chunks)


def check_icons(core):
    """Проверяет соответствие реальным значкам в собранном пакете."""
    types = [f for f in formats() if f.role != "alias"]
    if sys.platform == "darwin":
        contents = core.parent.parent
        plist = plistlib.loads((contents / "Info.plist").read_bytes())
        check_mac_icon(contents / "Resources" / plist["CFBundleIconFile"])
        docs = {d["LSItemContentTypes"][0]: d for d in plist["CFBundleDocumentTypes"]}
        for f in types:
            asset = contents / "Resources" / docs[f.uti]["CFBundleTypeIconFile"]
            assert asset.name == f"{f.asset}.icns"
            check_mac_icon(asset)
        return
    share = core.parents[2] / "share"
    xml = ET.parse(share / "mime/packages/io.github.andqaz.Zyl.xml")
    for f in types:
        icon = xml.find(f'.//{{*}}mime-type[@type="{f.mime}"]/{{*}}icon').get("name")
        for size in (16, 24, 32, 48, 64, 128, 256, 512):
            asset = share / f"icons/hicolor/{size}x{size}/mimetypes/{icon}.png"
            for image in (asset, asset.parent.parent / "apps/zyl.png"):
                header = image.read_bytes()[:24]
                assert header[:8] == b"\x89PNG\r\n\x1a\n"
                assert header[16:24] == size.to_bytes(4, "big") * 2, image


def job(core, *args, destination="UseArchiveName"):
    """Держит stdin открытым, пока фоновая задача принимает команды интерфейса."""
    env = dict(os.environ, ZYL_ROOT=destination)
    with subprocess.Popen([core, "desktop-job", *args], stdin=subprocess.PIPE, env=env) as child:
        child.stdin.write(b"\n")
        child.stdin.flush()
        if child.wait(timeout=90):
            raise RuntimeError(args)


def main():
    """Сверяет содержимое и хеш при полном и выборочном извлечении."""
    core = Path(sys.argv[1]).resolve(strict=True) if len(sys.argv) == 2 else next(
        p
        for p in Path("build/unix-release").rglob("zyl")
        if p.parent.name in ("MacOS", "zyl") and p.is_file() and not p.is_symlink()
    ).resolve()
    check_icons(core)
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
            if single:
                # Автоматический режим кладёт одиночный файл рядом с архивом.
                auto = root / ("auto-" + ext)
                auto.mkdir()
                job(core, "extract", image, auto / image.stem, destination="UseArchiveRoot")
                assert hashlib.sha256((auto / name).read_bytes()).digest() == digest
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
