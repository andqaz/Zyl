"""Проверяет границы ISO, метаданные ZIP, 7z и ZYL, ссылки TAR.
Работает с установленным CLI или его проверенной копией внутри каталога build.
"""
import io
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
import tarfile
import tempfile

from stress import measure, sha

STAMP = 1700000001123456700


def convert(cli, src, dst, secret=None):
    """Запускает конвертацию через публичный протокол, пароль передаёт в stdin."""
    opts = ["--password-stdin"] if secret else []
    subprocess.run([cli, "repack-stream", *opts, src, dst, "5"],
                   input=secret, check=True, timeout=120)


def password_retry(work, cli, seven):
    """Ошибки чтения зашифрованного блока должны позволять повтор ввода пароля."""
    data = work / "source.txt"
    data.write_bytes(b"Zyl test line" * 8192)
    for method in ("Copy", "LZMA2"):
        archive = work / (method + ".7z")
        subprocess.run([seven, "a", "-bso0", "-pvalid", "-m0=" + method, archive, data],
                       check=True, timeout=30)
        for password in [b"wrong0", b"wrong1", b"wrong2", b"valid"]:
            result = subprocess.run([cli, "test", "--password-stdin", archive],
                                    input=password + b"\n", capture_output=True, timeout=30)
            if password == b"valid":
                result.check_returncode()
            else:
                assert result.returncode == 1 and b"password" in result.stderr.lower(), result.stderr


def dates(work, cli, seven):
    """Проверяет время с точностью 100 нс, Unicode и нулевые файлы."""
    root = work / "project"
    root.mkdir()
    item = root / "Résumé-Қазақша-日本語.txt"
    item.write_bytes(b"sample")
    (root / "empty").mkdir()
    (root / "zero").touch()
    os.utime(item, ns=(STAMP, STAMP))
    src = work / "first.zip"
    subprocess.run([cli, "pack", root, src], check=True)
    for suffix in ("zip", "7z", "tar.gz", "zip"):
        dst = work / ("data-" + src.stem + "." + suffix)
        convert(cli, src, dst)
        subprocess.run([seven, "t", "-bso0", dst], check=True)
        out = work / ("unpack-" + dst.name)
        subprocess.run([cli, "extract", dst, out], check=True)
        assert (out / "empty").is_dir() and (out / "zero").stat().st_size == 0
        result = out / item.name
        assert sha(result) == sha(item)
        assert result.stat().st_mtime_ns == item.stat().st_mtime_ns, (suffix, result.stat().st_mtime_ns)
        src = dst


def snapshot(work, cli):
    """Проверяет шифрование и сохранение связей при смене уровня ZYL."""
    root = work / "snapshot"
    root.mkdir()
    file = root / "data"
    with file.open("wb") as stream:
        stream.write(b"start")
        stream.seek(8 << 20)
        stream.write(b"end")
    os.link(file, root / "second")
    os.utime(file, ns=(STAMP, STAMP))
    for tag, key in (("protected", b"test\n"), ("plain", None)):
        src = work / (tag + ".zyl")
        dst = work / ("copy-" + src.name)
        opts = ["--password-stdin"] if key else []
        subprocess.run([cli, "pack", *opts, "-level", "1", root, src], input=key, check=True)
        convert(cli, src, dst, key)
        if key:
            assert subprocess.run([cli, "test", dst], capture_output=True).returncode == 1
        out = work / tag
        subprocess.run([cli, "extract", *opts, dst, out], input=key, check=True)
        assert sha(out / "data") == sha(file)
        assert os.path.samefile(out / "data", out / "second")
        assert (out / "data").stat().st_mtime_ns == file.stat().st_mtime_ns


def links(work, cli):
    """Проверяет жёсткие ссылки и отказ при попытке выхода за корень."""
    src = work / "input.tar"
    with tarfile.open(src, "w") as t:
        item = tarfile.TarInfo("file")
        item.size = 4
        t.addfile(item, io.BytesIO(b"data"))
        alias = tarfile.TarInfo("sub/alias")
        alias.type = tarfile.LNKTYPE
        alias.linkname = "file"
        t.addfile(alias)
    for ext in ("tar.gz", "zip", "7z", "zyl"):
        dest = work / ("links." + ext)
        convert(cli, src, dest)
        out = work / ("restored-" + ext)
        subprocess.run([cli, "extract", dest, out], check=True)
        assert (out / "sub/alias").read_bytes() == b"data"
        if ext in ("zyl", "tar.gz"):
            assert os.path.samefile(out / "file", out / "sub/alias")
    broken = work / "unsafe.tar"
    with tarfile.open(broken, "w") as t:
        alias.linkname = "../outside"
        t.addfile(alias)
    out = work / "rejected"
    assert subprocess.run([cli, "extract", broken, out], capture_output=True).returncode == 1
    assert not out.exists()


def image(work, cli, seven, report):
    """Проверяет два экстента ISO и данные по обе стороны границы 4 ГиБ."""
    folder = work / "image"
    folder.mkdir()
    path = folder / "boundary.bin"
    with path.open("wb") as f:
        f.write(b"Zyl")
        f.seek((1 << 32) - 2049)
        f.write(bytes(range(256)) * 12)
    os.utime(path, (1700000001, 1700000001))
    dest = work / "boundary.iso"
    report.update(size=path.stat().st_size, digest=sha(path))
    report["pack"] = measure(cli, "pack", folder, dest)
    report["image_size"] = dest.stat().st_size
    report["seven_test"] = measure(seven, "t", "-bso0", dest)
    report["extract"] = measure(cli, "extract", dest, work / "unpacked")
    restored = work / "unpacked" / path.name
    assert sha(restored) == report["digest"]
    assert int(restored.stat().st_mtime) == 1700000001


def main(base, cli, seven):
    """Сохраняет результаты всех независимых проверок, в том числе отказов."""
    report = dict(host=platform.platform(), cpu=os.cpu_count(), binary=sha(cli),
                  reference=sha(seven), passed=[], failures={})
    for check, args in [(password_retry, (seven,)), (dates, (seven,)), (snapshot, ()), (links, ()), (image, (seven, report))]:
        try:
            with tempfile.TemporaryDirectory(dir=base) as tmp:
                check(Path(tmp), cli, *args)
            report["passed"].append(check.__name__)
        except Exception as error:
            report["failures"][check.__name__] = repr(error)
        report["ok"] = not report["failures"]
        (base / "priority.json").write_text(json.dumps(report, indent=2), encoding="utf8")
    print(report["passed"], report["failures"])
    return int(not report["ok"])


if __name__ == "__main__":
    sys.exit(main(*(Path(p).resolve(strict=True) for p in sys.argv[1:])))
