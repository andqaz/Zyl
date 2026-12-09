"""Сравнивает пути и SHA-256 штатного тома macOS с результатом команд Zyl и 7-Zip.
Проверка каталогов включает пустые папки. Различия Unicode видны в JSON-отчёте.
"""

import hashlib
import json
import shutil
import subprocess
import sys
import tempfile
import unicodedata
from pathlib import Path


def tree(root):
    """Возвращает точные относительные пути, включая форму Unicode, и хеши файлов."""
    return {
        p.relative_to(root).as_posix(): None
        if p.is_dir()
        else hashlib.sha256(p.read_bytes()).hexdigest()
        for p in root.rglob("*")
    }


def compare(expected, actual):
    if actual != expected:
        missing = sorted(expected.keys() - actual.keys())
        extra = sorted(actual.keys() - expected.keys())
        changed = sorted(
            p for p in expected.keys() & actual.keys() if expected[p] != actual[p]
        )
        raise AssertionError(
            ascii({"missing": missing, "extra": extra, "changed": changed})
        )


def run(zyl):
    engine = shutil.which("7zz") or shutil.which("7z")
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        src, mount, image = root / "source", root / "mount", root / "unicode.dmg"
        mount.mkdir()
        for name in (
            "Қазақша.txt;1",
            "Қазақша.txt",
            "Қазақша/файл.txt;1",
            "Қазақша/файл.txt",
            "ZYL/Привет.txt",
            "中文/日本語.txt",
            "Ελληνικά/δοκιμή.txt",
            "العربية/ملف.txt",
            "Résumé/café.txt",
            "decomposed/e\u0301.txt",
            "Emoji/📦.txt",
        ):
            f = src / name
            f.parent.mkdir(parents=True, exist_ok=True)
            f.write_text("Zyl — " + name, encoding="utf-8")
        (src / "Пустая").mkdir()
        subprocess.run([zyl, "pack", src, image], check=True)
        subprocess.run(
            [
                "hdiutil",
                "attach",
                "-readonly",
                "-nobrowse",
                "-mountpoint",
                mount,
                image,
            ],
            check=True,
        )
        try:
            expected = tree(mount)
            normalize = lambda entries: {
                unicodedata.normalize("NFD", k): v for k, v in entries.items()
            }
            compare(normalize(tree(src)), normalize(expected))
        finally:
            subprocess.run(["hdiutil", "detach", mount], check=True)
        raw = root / "direct" / "ZYL"
        subprocess.run([engine, "x", "-y", "-spe", "-o" + str(raw), image], check=True)
        compare(expected, tree(raw))
        extracted = root / "out"
        subprocess.run([zyl, "extract", image, extracted], check=True)
        compare(expected, tree(extracted))
        listing = json.loads(subprocess.check_output([zyl, "catalog", image]))
        if sorted(e["Name"] for e in listing) != sorted(expected):
            raise AssertionError(ascii(listing))
        selected = ["Қазақша.txt;1", "decomposed", "中文", "Пустая"]
        subset = {
            k: v
            for k, v in expected.items()
            if any(k == n or k.startswith(n + "/") for n in selected)
        }
        manifest = root / "selection.json"
        manifest.write_text(
            json.dumps([{"Name": n} for n in selected]), encoding="utf-8"
        )
        target = root / "selected"
        target.mkdir()
        with subprocess.Popen(
            [zyl, "desktop-job", "selection", image, target, manifest],
            stdin=subprocess.PIPE,
        ) as child:
            child.stdin.write(b"\n")
            child.stdin.flush()
            if child.wait(timeout=60):
                raise RuntimeError("desktop selection failed")
        compare(subset, tree(target))
        for name, digest in expected.items():
            if digest is not None:
                data = subprocess.check_output([zyl, "read", "--", image, name])
                assert hashlib.sha256(data).hexdigest() == digest, ascii(name)
                composed = unicodedata.normalize("NFC", name)
                if composed != name:
                    data = subprocess.check_output([zyl, "read", "--", image, composed])
                    assert hashlib.sha256(data).hexdigest() == digest, ascii(composed)
        print(json.dumps(expected, ensure_ascii=False, indent=2))
        return expected


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(
        json.dumps(run(Path(sys.argv[1]).resolve()), ensure_ascii=False, indent=2)
        + "\n",
        encoding="utf-8",
    )
