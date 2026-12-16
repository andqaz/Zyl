"""Собирает нативную поставку Zyl на целевой системе, включая проверенный 7zz.
GTK и AppKit берутся из системного SDK. Пароли и архивные данные обрабатывает ядро Go.
"""

import argparse
import os
import platform
import plistlib
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from codecs_build import build_codecs
from mac_locales import LOCALIZATIONS, build_languages
from document_types import TYPES, linux_documents, mac_documents

ROOT = Path(__file__).resolve().parents[1]
RELEASE = "1.8.0"


def run(*cmd, **kwargs):
    subprocess.run(cmd, cwd=ROOT, check=True, **kwargs)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, default=ROOT / "build" / "unix-release")
    parser.add_argument("--mac-arch", choices=("arm64", "amd64"), help="Target architecture on macOS")
    args = parser.parse_args()
    system = platform.system().lower()
    arch = {"x86_64": "amd64", "aarch64": "arm64", "arm64": "arm64"}[platform.machine()]
    if args.mac_arch and system != "darwin":
        parser.error("--mac-arch requires macOS")
    if args.mac_arch:
        arch = args.mac_arch
    mac_cpu = "x86_64" if arch == "amd64" else "arm64"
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
    if system == "darwin":
        build_languages(resources)
    else:
        for lang in ["en", "ru", "kk"]:
            shutil.copy2(
                ROOT / f"windows/Zyl.Desktop/Languages/{lang}.json", resources / "Languages"
            )
        shutil.copytree(ROOT / "unix/help", resources / "Help", dirs_exist_ok=True)
        shutil.copy2(ROOT / "docs/help/help.css", resources / "Help")
    shutil.copy2(ROOT / "LICENSE", licenses / "Zyl-License.txt")
    shutil.copy2(ROOT / "internal/unpack/rardecode-LICENSE.txt", licenses)
    shutil.copy2(ROOT / "internal/zipname/chardet-LICENSE.txt", licenses)
    if system == "linux":
        icon = ROOT / "windows/Zyl.Desktop/Assets/Zyl.png"
        shutil.copy2(icon, resources)
        for asset in {f.asset + ".png" for f in TYPES}:
            shutil.copy2(icon.parent / asset, resources)
    if system == "darwin":
        os.environ.setdefault("MACOSX_DEPLOYMENT_TARGET", "13.0")
        os.environ.update(GOARCH=arch, CC=f"clang -arch {mac_cpu}", CXX=f"clang++ -arch {mac_cpu}")
    native = ROOT / "build" / "unix-codecs" / (system + "-" + arch)
    build_codecs(native, mac_cpu if system == "darwin" else None)
    run(sys.executable, ROOT / "native/rar/build.py", "--out", native / "rar")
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
        f"-modfile={native / 'rar/zyl-rar.mod'}",
        "-tags",
        "zyl_native,zyl_rar",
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
            "DEBIAN",
        ]:
            (package / name).mkdir(parents=True, exist_ok=True)
        launcher = (ROOT / "unix/linux/launch.sh").read_text().replace("@VERSION@", RELEASE)
        for name in ("zyl","zyl-viewer"):
            entry = package / "usr/bin" / name
            if entry.is_symlink():
                entry.unlink()
            entry.write_text(launcher)
            entry.chmod(0o755)
        shutil.copy2(
            ROOT / "unix/linux/io.github.andqaz.Zyl.desktop",
            package / "usr/share/applications",
        )
        shutil.copy2(
            ROOT / "unix/linux/zyl_nautilus.py",
            package / "usr/share/nautilus-python/extensions",
        )
        for size in (16, 24, 32, 48, 64, 128, 256, 512):
            apps = package / f"usr/share/icons/hicolor/{size}x{size}/apps"
            apps.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / f"unix/icons/zyl-{size}.png", apps / "zyl.png")
        linux_documents(package)
        (package / "DEBIAN/control").write_text(
            f"Package: zyl\nVersion: {RELEASE}\nArchitecture: {arch}\nMaintainer: Zyl project <andqaz@users.noreply.github.com>\nDepends: libgtk-3-0, libjson-glib-1.0-0, libglib2.0-0, libarchive-tools\nRecommends: python3-nautilus, pkexec\nDescription: Native GTK archive viewer for ZIP and 7z\n"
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
            "-arch", mac_cpu,
            "-O2",
            "-fobjc-arc",
            "-mmacosx-version-min=13",
            "-framework",
            "AppKit",
            "-framework",
            "UniformTypeIdentifiers",
            "-framework",
            "Quartz",
            "unix/macos/viewer.m",
            "unix/task.c",
            "unix/queue.c",
            "unix/editor.c",
            "-o",
            bin_dir / "ZylViewer",
        )
        shutil.copy2(ROOT / "unix/icons/Zyl.icns", resources)
        info = {
            "CFBundleIdentifier": "io.github.andqaz.Zyl",
            "CFBundleName": "Zyl",
            "CFBundleExecutable": "ZylViewer",
            "CFBundlePackageType": "APPL",
            "CFBundleVersion": str(sum(int(n) * scale for n, scale in zip(RELEASE.split("."), (10000, 100, 1)))),
            "CFBundleShortVersionString": RELEASE,
            "CFBundleIconFile": "Zyl.icns",
            "LSMinimumSystemVersion": "13.0",
            "CFBundleDevelopmentRegion": "en",
            "CFBundleLocalizations": LOCALIZATIONS,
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
                    else [f.uti for f in TYPES if f.role != "alias"],
                    "NSUserData": action,
                }
                for action, label in [
                    ("view", "View in Zyl"),
                    ("pack", "Compress with Zyl"),
                    ("extract", "Extract with Zyl"),
                ]
            ],
            **mac_documents(resources),
        }
        (package / "Contents/Info.plist").write_bytes(plistlib.dumps(info))
        for binary in ["7zz", "zyl", "ZylViewer"]:
            run("lipo", bin_dir / binary, "-verify_arch", mac_cpu)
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
