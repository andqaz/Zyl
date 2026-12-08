"""Собирает нативную поставку Zyl на целевой системе, включая проверенный 7zz.
GTK и AppKit берутся из системного SDK. Пароли и архивные данные обрабатывает ядро Go.
"""

import argparse
import os
import platform
import plistlib
import shutil
import subprocess
import tempfile
from pathlib import Path

from codecs_build import build_codecs

ROOT = Path(__file__).resolve().parents[1]
RELEASE = "1.0.6"


def run(*cmd, **kwargs):
    subprocess.run(cmd, cwd=ROOT, check=True, **kwargs)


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
    shutil.copytree(ROOT / "unix/help", resources / "Help", dirs_exist_ok=True)
    shutil.copy2(ROOT / "docs/help/help.css", resources / "Help")
    shutil.copy2(ROOT / "LICENSE", licenses / "Zyl-MIT.txt")
    shutil.copy2(ROOT / "internal/zipname/chardet-LICENSE.txt", licenses)
    icon = ROOT / "windows/Zyl.Desktop/Assets/Zyl.png"
    shutil.copy2(icon, resources)
    for asset in ["Zip.png", "SevenZip.png"]:
        shutil.copy2(icon.parent / asset, resources)
    if system == "darwin":
        os.environ.setdefault("MACOSX_DEPLOYMENT_TARGET", "13.0")
    native = ROOT / "build" / "unix-codecs" / (system + "-" + arch)
    build_codecs(native)
    shutil.copy2(native / "7zz", bin_dir)
    for license in native.glob("*.txt"):
        shutil.copy2(license, licenses)
    build_env = {
        **os.environ,
        "CGO_ENABLED": "1",
        "CGO_CFLAGS": "-I" + str(native),
        "CGO_LDFLAGS": str(native / "libdeflate.a"),
    }
    run("go", "test", "-tags", "zyl_native", "./internal/fastzip", env=build_env)
    run(
        "go",
        "build",
        "-tags",
        "zyl_native",
        "-trimpath",
        "-ldflags",
        "-s -w",
        "-o",
        bin_dir / "zyl",
        "./cmd/zyl",
        env=build_env,
    )
    if system == "linux":
        flags = subprocess.check_output(
            [
                "pkg-config",
                "--cflags",
                "--libs",
                "gtk+-3.0",
                "json-glib-1.0",
                "gio-unix-2.0",
            ],
            text=True,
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
            "usr/share/nautilus-python/extensions",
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
        shutil.copy2(
            ROOT / "unix/linux/zyl_nautilus.py",
            package / "usr/share/nautilus-python/extensions",
        )
        shutil.copy2(icon, package / "usr/share/icons/hicolor/256x256/apps/zyl.png")
        (package / "DEBIAN/control").write_text(
            f"Package: zyl\nVersion: {RELEASE}\nArchitecture: {arch}\nMaintainer: Zyl project <andqaz@users.noreply.github.com>\nDepends: libgtk-3-0, libjson-glib-1.0-0, libglib2.0-0\nRecommends: python3-nautilus, pkexec\nDescription: Native GTK archive viewer for ZIP and 7z\n"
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
            "-framework",
            "UniformTypeIdentifiers",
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
            "CFBundleVersion": "10604",
            "CFBundleShortVersionString": RELEASE,
            "CFBundleIconFile": "Zyl.icns",
            "LSMinimumSystemVersion": "13.0",
            "CFBundleDevelopmentRegion": "en",
            "CFBundleLocalizations": ["en", "ru", "kk"],
            "NSHighResolutionCapable": True,
            "NSDownloadsFolderUsageDescription": "Zyl reads selected archives and writes extracted files in Downloads.",
            "NSDocumentsFolderUsageDescription": "Zyl reads selected archives and writes extracted files in Documents.",
            "NSDesktopFolderUsageDescription": "Zyl reads selected archives and writes extracted files on your Desktop.",
            "NSServices": [
                {
                    "NSMenuItem": {"default": label},
                    "NSMessage": "zyl" + action.capitalize(),
                    "NSPortName": "Zyl",
                    "NSRequiredContext": {},
                    "NSSendTypes": ["public.file-url", "NSFilenamesPboardType"],
                    "NSSendFileTypes": ["public.item"]
                    if action == "pack"
                    else ["public.zip-archive", "org.7-zip.7-zip-archive"],
                    "NSUserData": action,
                }
                for action, label in [
                    ("view", "View in Zyl"),
                    ("pack", "Compress with Zyl"),
                    ("extract", "Extract with Zyl"),
                ]
            ],
            "UTImportedTypeDeclarations": [
                {
                    "UTTypeIdentifier": "org.7-zip.7-zip-archive",
                    "UTTypeConformsTo": ["public.archive"],
                    "UTTypeTagSpecification": {"public.filename-extension": ["7z"]},
                }
            ],
            "CFBundleDocumentTypes": [
                {
                    "CFBundleTypeName": "ZIP / 7z",
                    "CFBundleTypeRole": "Editor",
                    "LSHandlerRank": "Alternate",
                    "LSItemContentTypes": [
                        "public.zip-archive",
                        "org.7-zip.7-zip-archive",
                    ],
                }
            ],
        }
        (package / "Contents/Info.plist").write_bytes(plistlib.dumps(info))
        for binary in ["7zz", "zyl", "ZylViewer"]:
            run("codesign", "--force", "--sign", "-", bin_dir / binary)
        run("codesign", "--force", "--sign", "-", package)
        run("codesign", "--verify", "--deep", "--strict", package)
        with tempfile.TemporaryDirectory(dir=work) as folder:
            contents = Path(folder)
            run("ditto", package, contents / "Zyl.app")
            (contents / "Applications").symlink_to("/Applications")
            run(
                "hdiutil",
                "create",
                "-ov",
                "-fs",
                "HFS+",
                "-format",
                "UDZO",
                "-volname",
                "Zyl",
                "-srcfolder",
                contents,
                output / f"Zyl-{RELEASE}-macOS-{arch}.dmg",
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
