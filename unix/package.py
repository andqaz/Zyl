"""Собирает нативную поставку Zyl на целевой системе, включая проверенный 7zz.
GTK и AppKit берутся из системного SDK. Пароли и архивные данные обрабатывает ядро Go.
"""

import argparse
import json
import os
import platform
import plistlib
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from codecs_build import build_codecs
from document_types import LINUX_ICONS, TYPES, linux_documents, mac_documents
from mac_guide import build_guides
from mac_locales import LOCALIZATIONS, build_languages, translations

ROOT = Path(__file__).resolve().parents[1]
RELEASE = "1.8.1"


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
        languages = translations()
        for lang, words in languages.items():
            (resources / "Languages" / f"{lang}.json").write_text(
                json.dumps(words, ensure_ascii=False), encoding="utf8")
        (resources / "version").write_text(RELEASE)
        (resources / "formats.json").write_text(
            json.dumps({f.ext: [f.role, f.asset] for f in TYPES}), encoding="utf8")
        build_guides(resources / "Help", languages, linux=True)
    shutil.copy2(ROOT / "LICENSE", licenses / "Zyl-License.txt")
    shutil.copy2(ROOT / "internal/unpack/rardecode-LICENSE.txt", licenses)
    shutil.copy2(ROOT / "internal/zipname/chardet-LICENSE.txt", licenses)
    if system == "linux":
        shutil.copy2(LINUX_ICONS / "256x256/apps/zyl.png", resources / "Zyl.png")
        for asset in {f.asset for f in TYPES}:
            icon = LINUX_ICONS / f"256x256/mimetypes/zyl-{asset.lower()}.png"
            shutil.copy2(icon, resources / (asset + ".png"))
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
        gtk4 = subprocess.check_output(["pkg-config", "--cflags", "--libs", "gtk4"], text=True)
        run("cc", "-O2", "-shared", "-fPIC", "unix/linux/file_provider.c",
            "-o", bin_dir / "file-provider.so", *gtk4.split())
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
            bin_dir / "Zyl-classic",
            *flags,
        )
        shutil.copytree(ROOT / "unix/linux/desktop", bin_dir / "desktop", dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns("__pycache__"))
        entry = bin_dir / "desktop/app.py"
        entry.chmod(0o755)
        viewer = bin_dir / "Zyl"
        if viewer.exists() or viewer.is_symlink():
            viewer.unlink()
        viewer.symlink_to("desktop/app.py")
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
        linux_documents(package)
        for hook in ("postinst", "postrm"):
            script = package / "DEBIAN" / hook
            script.write_text((ROOT / "unix/linux/icon-cache.sh").read_text(encoding="utf-8"), encoding="utf-8")
            script.chmod(0o755)
        (package / "DEBIAN/control").write_text(
            f"Package: zyl\nVersion: {RELEASE}\nArchitecture: {arch}\nMaintainer: Zyl project <andqaz@users.noreply.github.com>\nDepends: python3-gi, gir1.2-gtk-4.0 (>= 4.10), gir1.2-adw-1 (>= 1.4), libgtk-3-0, libjson-glib-1.0-0, libglib2.0-0, libarchive-tools\nRecommends: python3-nautilus, pkexec\nDescription: Native GTK 4 archive manager\n"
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
