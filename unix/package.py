"""Собирает нативную поставку Zyl на целевой системе, включая проверенный 7zz.
GTK и AppKit берутся из системного SDK. Пароли и архивные данные обрабатывает ядро Go.
"""

import argparse
import hashlib
import os
import platform
import plistlib
import shutil
import subprocess
import tarfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RELEASE = "1.0.6"
CODECS = {
    ("linux", "amd64"): (
        "linux-x64",
        "2b539cf067b2ad48e1baa5093dbaa8818b73542d1222a0ffde9dc5f2922ea62e",
    ),
    ("linux", "arm64"): (
        "linux-arm64",
        "edcc408aacce77da5223728f2eceb5e9f6dc713b8a9df934ad21e2a7f7560627",
    ),
    ("darwin", "amd64"): (
        "mac-x64",
        "3af68b124052da7fc2a246c96b0bea6a68bfee389baa788f4cead1a133445586",
    ),
    ("darwin", "arm64"): (
        "mac",
        "b6f17920b4240940461dac8ef4009891881ac44d2a5ead625ede2ec8472185dd",
    ),
}


def run(*cmd, **kwargs):
    subprocess.run(cmd, cwd=ROOT, check=True, **kwargs)


def codec(system, arch, dest, licenses, work):
    suffix, digest = CODECS[system, arch]
    name = f"7z2606-{suffix}.tar.xz"
    archive = work / name
    if not archive.exists():
        urllib.request.urlretrieve(
            "https://github.com/ip7z/7zip/releases/download/26.06/" + name, archive
        )
    if hashlib.sha256(archive.read_bytes()).hexdigest() != digest:
        raise ValueError("7-Zip checksum: " + name)
    with tarfile.open(archive) as source:
        for member in source:
            filename = Path(member.name).name
            if not member.isfile():
                continue
            if filename == "7zz":
                out = dest / "7zz"
            elif filename.lower() in {"license.txt", "copying.txt"}:
                out = licenses / ("7zip-" + filename)
            else:
                continue
            out.write_bytes(source.extractfile(member).read())
    (dest / "7zz").chmod(0o755)
    if not list(licenses.glob("7zip-*")):
        raise ValueError("Missing codec license")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, default=ROOT / "build" / "unix-release")
    args = parser.parse_args()
    system = platform.system().lower()
    arch = {"x86_64": "amd64", "aarch64": "arm64", "arm64": "arm64"}[platform.machine()]
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    work = output / (system + "-" + arch)
    work.mkdir(exist_ok=True)
    if system == "linux":
        package = work / "package"
        bin_dir = package / "usr/lib/zyl"
        resources = bin_dir
    else:
        package = work / "Zyl.app"
        bin_dir = package / "Contents/MacOS"
        resources = package / "Contents/Resources"
    licenses = resources / "Licenses"
    for path in [bin_dir, licenses, resources / "Languages"]:
        path.mkdir(parents=True, exist_ok=True)
    for lang in ["en", "ru", "kk"]:
        shutil.copy2(
            ROOT / f"windows/Zyl.Desktop/Languages/{lang}.json", resources / "Languages"
        )
    shutil.copytree(ROOT / "docs/help", resources / "Help",dirs_exist_ok=True)
    shutil.copy2(ROOT / "LICENSE", licenses / "Zyl-MIT.txt")
    shutil.copy2(ROOT / "internal/zipname/chardet-LICENSE.txt", licenses)
    icon = ROOT / "windows/Zyl.Desktop/Assets/Zyl.png"
    shutil.copy2(icon, resources)
    codec(system, arch, bin_dir, licenses, work)
    run(
        "go",
        "build",
        "-trimpath",
        "-ldflags",
        "-s -w",
        "-o",
        bin_dir / "zyl",
        "./cmd/zyl",
        env={**os.environ, "CGO_ENABLED": "0"},
    )
    if system == "linux":
        flags = subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "gtk+-3.0", "json-glib-1.0"], text=True
        ).split()
        run(
            "cc",
            "-O2",
            "unix/linux/viewer.c",
            "unix/task.c",
            "unix/queue.c",
            "unix/editor.c",
            "-o",
            bin_dir / "Zyl",
            *flags,
        )
        for name in [
            "usr/bin",
            "usr/share/applications",
            "usr/share/icons/hicolor/256x256/apps",
            "DEBIAN",
        ]:
            (package / name).mkdir(parents=True, exist_ok=True)
        link = package / "usr/bin/zyl"
        if not link.exists():
            link.symlink_to("../lib/zyl/zyl")
        shutil.copy2(
            ROOT / "unix/linux/io.github.andqaz.Zyl.desktop",
            package / "usr/share/applications",
        )
        shutil.copy2(icon, package / "usr/share/icons/hicolor/256x256/apps/zyl.png")
        (package / "DEBIAN/control").write_text(
            f"Package: zyl\nVersion: {RELEASE}\nArchitecture: {arch}\nMaintainer: Zyl project <andqaz@users.noreply.github.com>\nDepends: libgtk-3-0, libjson-glib-1.0-0, libglib2.0-0\nDescription: Native GTK archive viewer for ZIP and 7z\n"
        )
        run(
            "dpkg-deb",
            "--root-owner-group",
            "--build",
            package,
            output / f"Zyl-{RELEASE}-linux-{arch}.deb",
        )
    else:
        run(
            "clang",
            "-O2",
            "-fobjc-arc",
            "-mmacosx-version-min=13",
            "-framework",
            "AppKit",
            "unix/macos/viewer.m",
            "unix/task.c",
            "unix/queue.c",
            "unix/editor.c",
            "-o",
            bin_dir / "ZylViewer",
        )
        # Finder использует контейнер ICNS. Сохраняем исходное разрешение значка.
        import struct

        png = icon.read_bytes()
        size = struct.unpack(">I", png[16:20])[0]
        kind = {
            16: b"icp4",
            32: b"icp5",
            64: b"icp6",
            128: b"ic07",
            256: b"ic08",
            512: b"ic09",
            1024: b"ic10",
        }[size]
        (resources / "Zyl.icns").write_bytes(
            b"icns"
            + struct.pack(">I", len(png) + 16)
            + kind
            + struct.pack(">I", len(png) + 8)
            + png
        )
        info = {
            "CFBundleIdentifier": "io.github.andqaz.Zyl",
            "CFBundleName": "Zyl",
            "CFBundleExecutable": "ZylViewer",
            "CFBundlePackageType": "APPL",
            "CFBundleVersion": RELEASE,
            "CFBundleShortVersionString": RELEASE,
            "CFBundleIconFile": "Zyl.icns",
            "LSMinimumSystemVersion": "13.0",
            "CFBundleDevelopmentRegion": "en",
            "CFBundleLocalizations": ["en", "ru", "kk"],
            "NSHighResolutionCapable": True,
            "NSServices":[{"NSMenuItem":{"default":label},"NSMessage":"zylFiles","NSPortName":"Zyl","NSSendTypes":["public.file-url"],"NSUserData":action} for action,label in [("view","View in Zyl"),("pack","Compress with Zyl"),("extract","Extract with Zyl")]],
            "CFBundleDocumentTypes": [
                {
                    "CFBundleTypeName": "ZIP / 7z",
                    "CFBundleTypeRole": "Editor",
                    "LSHandlerRank": "Alternate",
                    "CFBundleTypeExtensions": ["zip", "7z"],
                }
            ],
        }
        (package / "Contents/Info.plist").write_bytes(plistlib.dumps(info))
        for binary in ["7zz", "zyl", "ZylViewer"]:
            run("codesign", "--force", "--sign", "-", bin_dir / binary)
        run("codesign", "--force", "--sign", "-", package)
        run("codesign", "--verify", "--deep", "--strict", package)
        run(
            "ditto",
            "-c",
            "-k",
            "--keepParent",
            package,
            output / f"Zyl-{RELEASE}-macOS-{arch}.zip",
        )
    assert (
        subprocess.check_output(
            [bin_dir / "zyl", "--version"], text=True, timeout=8
        ).strip()
        == f"Zyl {RELEASE}"
    )
    print(bin_dir, flush=True)


if __name__ == "__main__":
    main()
