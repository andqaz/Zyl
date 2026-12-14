"""Проверка переносимой сборки WinUI на изолированном наборе файлов.

Распаковывает локальную сборку, сравнивает содержимое после обратного
преобразования и проверяет источники загруженных библиотек UI.
"""

import ctypes
import hashlib
import io
import json
import os
import subprocess
import tarfile
import tempfile
import time
import zipfile
from pathlib import Path

import psutil
from viewer_controls import enum as windows
from viewer_controls import u
from winui_help import check_help

repo = Path(__file__).resolve().parents[2]
dist = repo / "build"
package = Path(os.environ.get("ZYL_TEST_PORTABLE", dist / "Zyl-WinUI3-Portable-x64.zip"))


def hashes(root: Path) -> dict[str, bytes]:
    """Возвращает SHA-256 тестовых файлов, сохраняя их имена."""
    files = [p for p in root.rglob("*") if p.is_file()]
    assert len(files) == 2
    return {p.name: hashlib.sha256(p.read_bytes()).digest() for p in files}


def hashes_from_zip(archive: Path) -> dict[str, bytes]:
    """Читает архив параллельно с Zyl и проверяет доступность его записей."""
    with zipfile.ZipFile(archive) as opened:
        return {
            Path(name).name: hashlib.sha256(opened.read(name)).digest()
            for name in opened.namelist()
            if not name.endswith("/")
        }


def check_manifest(root: Path, env: dict[str, str]) -> None:
    """Сверяет JSON с hashlib и проверяет все категории в поставляемом ядре."""
    tree = root / "контроль"
    tree.mkdir()
    files = {"мәтін.txt": b"abc", "changed": b"123", "missing": b""}
    for name, data in files.items():
        (tree / name).write_bytes(data)

    def run(*flags: str) -> bytes:
        return subprocess.check_output(
            [root / "zyl.exe", "hash", *flags, tree], cwd=root, env=env, timeout=15
        )

    raw = run("-create-manifest")
    assert json.loads(raw) == {
        name: hashlib.sha256(data).hexdigest() for name, data in files.items()
    }
    manifest = root / "sums.json"
    manifest.write_bytes(raw)
    assert run("-manifest", str(manifest)).strip() == b"SHA-256 OK: 3"
    (tree / "changed").write_bytes(b"321")
    (tree / "missing").unlink()
    (tree / "extra").write_bytes(b"abc")
    assert json.loads(run("-compare", str(manifest))) == {
        "Matched": 1,
        "Changed": ["changed"],
        "Missing": ["missing"],
        "Extra": ["extra"],
    }
    print("SHA-256 OK")


def check_direct_conversion(root: Path, env: dict[str, str]) -> None:
    """Проверяет прямое преобразование, отказ при неверной CRC и занятое назначение."""
    exe = root / "zyl.exe"
    original = root / "test.zip"
    source = original.read_bytes()
    damaged = root / "bad-crc.zip"
    with zipfile.ZipFile(original) as archive:
        offset = archive.start_dir + 16
    broken = bytearray(source)
    broken[offset] ^= 1
    damaged.write_bytes(broken)
    for ext in ("zip", "7z"):
        dest = root / ("direct." + ext)
        folder = root / ("check-" + ext)
        for archive, success in [(damaged, False), (original, True), (original, False)]:
            result = subprocess.run(
                [exe, "repack-zip", archive, dest, "1"],
                check=False,
                cwd=root,
                env=env,
                capture_output=True,
                timeout=30,
            )
            assert (result.returncode == 0) == success, result.stderr
            if archive == damaged:
                assert not dest.exists()
            elif success:
                saved = dest.read_bytes()
            else:
                assert dest.read_bytes() == saved
        subprocess.run(
            [exe, "extract", dest, folder], cwd=root, env=env, timeout=30, check=True
        )
        assert hashes(folder) == hashes(root / "Тест")
        assert not list(root.glob(".zyl-convert-*"))
    assert original.read_bytes() == source
    print("Direct ZIP and 7z conversion OK")


def check_demand_conversion(root: Path, env: dict[str, str]) -> None:
    """Проверяет запросы 7z за границей 32 МиБ и обрыв при повреждении ZIP."""
    source = root / "large.zip"
    target = root / "large.7z"
    names = ["я.txt", "a.bin", "b.txt", "файл.ini", "z.log"]
    block = bytes(range(256)) * 40000
    with zipfile.ZipFile(source, "w") as archive:
        for name in names:
            archive.writestr(name, block, zipfile.ZIP_DEFLATED)
        archive.writestr("empty/", b"")
        archive.writestr("empty/b.txt", b"abc", zipfile.ZIP_BZIP2)
        archive.writestr("empty.txt", b"")
    exe = root / "zyl.exe"
    args = [exe, "repack-zip", source, target, "1"]
    subprocess.run(args, env=env, timeout=45, check=True, capture_output=True)
    dest = root / "verified"
    subprocess.run([exe, "extract", target, dest], env=env, timeout=20, check=True)
    for name in names:
        assert (dest / name).read_bytes() == block
    assert (dest / "empty/b.txt").read_bytes() == b"abc"
    assert (dest / "empty.txt").read_bytes() == b""
    with zipfile.ZipFile(source) as archive:
        offset = archive.start_dir + 16
    damaged = bytearray(source.read_bytes())
    damaged[offset] ^= 1
    source.write_bytes(damaged)
    args[3] = root / "invalid.7z"
    result = subprocess.run(args, env=env, timeout=30, capture_output=True, check=False)
    assert result.returncode and not args[3].exists()
    assert not list(root.glob(".zyl-convert-*"))
    tar = root / "source.tar"
    with tarfile.open(tar, "w") as archive:
        archive.add(dest, arcname=".")
    result7z = root / "from-tar.7z"
    subprocess.run(
        [exe, "repack-tar", tar, result7z, "1"],
        env=env, timeout=45, check=True, capture_output=True,
    )
    unpacked = root / "from-tar"
    subprocess.run([exe, "extract", result7z, unpacked], env=env, timeout=20, check=True)
    def manifest(folder: Path) -> dict[Path, bytes]:
        """Сравнивает относительные пути, включая одноимённые файлы разных папок."""
        return {
            path.relative_to(folder): hashlib.sha256(path.read_bytes()).digest()
            for path in folder.rglob("*") if path.is_file()
        }

    assert manifest(unpacked) == manifest(dest)
    with tarfile.open(tar, "w") as archive:
        link = tarfile.TarInfo("link")
        link.type = tarfile.SYMTYPE
        link.linkname = "../outside"
        archive.addfile(link)
    rejected = subprocess.run(
        [exe, "repack-tar", tar, args[3], "1"],
        env=env, timeout=15, check=False, capture_output=True,
    )
    assert rejected.returncode and b"ZYL_REPACK_FALLBACK" in rejected.stderr
    assert not args[3].exists()
    print("Demand 7z, TAR and BZIP2 OK")


def check_stream_conversion(root: Path, env: dict[str, str]) -> None:
    """Проверяет оба назначения, перестановку SDK и отказ при повреждении TAR.GZ."""
    source = root / "blocks.tar.gz"
    block = b"0123456789abcdef" * (256 * 1024)
    with tarfile.open(source, "w:gz", compresslevel=1) as archive:
        for i in reversed(range(10)):
            item = tarfile.TarInfo(f"block-{i}.txt")
            item.size = len(block) + 1
            archive.addfile(item, io.BytesIO(block + bytes([i])))
    exe = root / "zyl.exe"
    for fmt in ("zip", "7z"):
        dest = root / ("blocks." + fmt)
        subprocess.run(
            [exe, "repack-stream", source, dest, "1", "10"],
            check=True, capture_output=True, timeout=60, env=env,
        )
        check = root / ("blocks-" + fmt)
        subprocess.run(
            [exe, "extract", dest, check], check=True, capture_output=True, timeout=30, env=env,
        )
        for i in range(10):
            assert (check / f"block-{i}.txt").read_bytes() == block + bytes([i])
    damaged = bytearray(source.read_bytes())
    damaged[-8] ^= 1
    source.write_bytes(damaged)
    for fmt in ("zip", "7z"):
        dest = root / ("bad-trailer." + fmt)
        result = subprocess.run(
            [exe, "repack-stream", source, dest, "1"],
            check=False, capture_output=True, timeout=30, env=env,
        )
        assert result.returncode and not dest.exists()
    assert not list(root.glob(".zyl-order-*"))
    assert not list(root.glob(".zyl-convert-*"))
    print("Large TAR stream and trailer OK")


def check_window(root: Path, env: dict[str, str]) -> None:
    """Открывает тестовый ZIP и проверяет каталог и модули отдельного процесса."""
    u.GetPropW.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p]
    u.GetPropW.restype = ctypes.c_size_t
    proc = psutil.Popen(
        [root / "Zyl.Desktop.exe", "browse", root / "test.zip"], cwd=root, env=env
    )
    try:
        end = time.monotonic() + 15
        while time.monotonic() < end:
            assert proc.poll() is None
            if any(
                u.GetPropW(h, "ZylComplete") and u.GetPropW(h, "ZylRows") == 2
                for h in windows(proc.pid)
            ):
                break
            time.sleep(0.05)
        else:
            raise TimeoutError("ZIP не открыт")
        archive = root / "test.zip"
        assert hashes_from_zip(archive) == hashes(root / "Тест")
        for access in ("rename", "write"):
            try:
                if access == "rename":
                    archive.rename(root / "moved.zip")
                else:
                    with archive.open("r+b"):
                        pass
            except PermissionError as error:
                if access == "rename":
                    assert error.winerror == 32, error
            else:
                raise AssertionError(f"Открытый архив не защищён: {access}")
        modules = {
            Path(m.path).name.lower(): Path(m.path).parent for m in proc.memory_maps()
        }
        for dll in ("microsoft.ui.xaml.dll", "microsoft.windowsappruntime.dll"):
            assert modules[dll] == root
        assert not {"clr.dll", "coreclr.dll"}.intersection(modules)
    finally:
        for h in windows(proc.pid):
            if u.IsWindowVisible(h):
                u.PostMessageW(h, 16, 0, 0)
        try:
            proc.wait(8)
        except psutil.TimeoutExpired:
            proc.kill()
            proc.wait()
            raise
    archive.rename(root / "released.zip").rename(archive)
    with archive.open("r+b") as stream:
        assert stream.writable()
    print("WinUI and archive lock OK")


def main() -> None:
    """Проверяет данные и передачу имени файла и процента из автономного ядра."""
    with tempfile.TemporaryDirectory(prefix="Проверка Zyl ", dir=dist) as tmp:
        root = Path(tmp)
        with zipfile.ZipFile(package) as z:
            assert z.testzip() is None
            z.extractall(root)
        check_help(root)
        src = root / "Тест"
        src.mkdir()
        (src / "Мәтін.txt").write_bytes("Проверка Zyl".encode() * 500)
        (src / "data.bin").write_bytes(os.urandom(64000))
        windows_dir = Path(os.environ["SystemRoot"])
        env = dict(
            os.environ,
            PATH=os.pathsep.join(map(str, [windows_dir / "System32", windows_dir])),
        )
        for ext in [
            "zip",
            "7z",
            "tar",
            "tar.gz",
            "tar.xz",
            "tar.zst",
            "tar.bz2",
            "tar.lz4",
            "cab",
            "iso",
        ]:
            archive = root / ("test." + ext)
            dest = root / ("result." + ext)
            for args in [
                ["pack", "-level", "5", "--", src, archive],
                ["extract", "--", archive, dest],
            ]:
                result = subprocess.run(
                    [
                        root / "zyl.exe",
                        args[0],
                        "-progress-files",
                        "-progress",
                        *args[1:],
                    ],
                    cwd=root,
                    env=env,
                    check=True,
                    timeout=45,
                    stdout=subprocess.PIPE,
                )
                lines = result.stdout.splitlines()
                assert any(
                    line.startswith((b"CURRENT ", b"+ ", b"- "))
                    and line.endswith((b"data.bin", "Мәтін.txt".encode()))
                    for line in lines
                ), (args, lines[:15])
                assert any(
                    b"%" in line or line.startswith(b"PROGRESS ") for line in lines
                ), args
            assert hashes(dest) == hashes(src)
            if ext.startswith("tar."):
                converted = root / (ext + ".7z")
                restored = root / ("converted-" + ext)
                subprocess.run(
                    [root / "zyl.exe", "repack-tar", archive, converted, "1"],
                    check=True, env=env, capture_output=True, timeout=45,
                )
                subprocess.run(
                    [root / "zyl.exe", "extract", converted, restored],
                    check=True, env=env, capture_output=True, timeout=45,
                )
                assert hashes(restored) == hashes(src)
            print(ext, "OK")
        check_manifest(root, env)
        check_direct_conversion(root, env)
        check_demand_conversion(root, env)
        check_stream_conversion(root, env)
        check_window(root, env)


if __name__ == "__main__":
    main()
