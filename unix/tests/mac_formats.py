"""Проверяет протокол AppKit и целостность результатов на изолированных данных.

Передаёт тестовый пароль через stdin, держит канал отмены до выхода процесса
и удаляет созданные файлы вместе с рабочей папкой даже при ошибке.
"""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import zipfile


def job(*args, password="", fail=False, **options):
    """Запускает задачу с отдельным окружением и проверяет ожидаемый статус."""
    env = dict(os.environ, **options)
    with tempfile.TemporaryFile(dir=root) as out, tempfile.TemporaryFile(dir=root) as err:
        with subprocess.Popen([core, "desktop-job", *args], stdin=subprocess.PIPE,
                              stdout=out, stderr=err, env=env) as process:
            process.stdin.write((password + "\n").encode())
            process.stdin.flush()
            try:
                status = process.wait(timeout=90)
            except subprocess.TimeoutExpired:
                process.stdin.close()
                process.wait(timeout=10)
                raise
            err.seek(0)
            assert bool(status) == fail, (args, status, err.read()[:500])
            out.seek(0)
            return out.read()


def check():
    """Сверяет манифесты, изменения ZIP, конвертацию и многотомную запись."""
    source = root / "Input"
    source.mkdir()
    content = {"Алматы.txt": b"old", "remove.txt": b"obsolete", "data.bin": os.urandom(2450000)}
    for name, data in content.items():
        (source / name).write_bytes(data)
    archive = root / "Original.zip"
    job("pack", source, archive, ZYL_MAC_VERIFY="1")
    before = hashlib.sha256(archive.read_bytes()).digest()
    job("pack", source, archive, ZYL_MAC_VOLUME="1", fail=True)
    assert not list(root.glob("Original.zip.*"))
    inputs = root / "Inputs.json"
    inputs.write_text(json.dumps([dict(Name=n, Target=str(source / n)) for n in content]))
    for mode, data in [("pack", source), ("pack-list", inputs)]:
        protected = root / (mode + ".zip")
        job(mode, data, protected, password="sample", ZYL_MAC_VERIFY="1")
        restored = root / (mode + "-restored")
        job("extract", protected, restored, password="sample")
        assert {p.name: p.read_bytes() for p in restored.iterdir()} == content
    encrypted = root / "Private.7z"
    job("pack", source, encrypted, password="sample", ZYL_MAC_VERIFY="1", ZYL_MAC_SOLID="1")
    job("extract", encrypted, root / "Private", password="sample")
    assert {p.name: p.read_bytes() for p in (root / "Private").iterdir()} == content
    for ext in ("zip", "7z"):
        parent = root / ("Container." + ext)
        job("pack", archive, parent, password="sample")
        member = root / ("Inner-" + ext + ".zip")
        job("nested", parent, member, archive.name, password="sample")
        assert hashlib.sha256(member.read_bytes()).digest() == before
        job("nested", parent, member, archive.name, password="sample", fail=True)
        assert hashlib.sha256(member.read_bytes()).digest() == before
    print("PASS nested ZIP in encrypted ZIP and 7z, no overwrite")
    print("PASS encrypted single and multiple sources with verification, split collision")
    manifest = root / "SHA256.json"
    job("manifest", source, manifest)
    assert json.loads(job("audit", source, manifest))["Matched"] == 3
    print("PASS SHA-256 manifest")
    converted = root / "Copy.7z"
    job("convert", archive, converted)
    job("convert", converted, root / "Roundtrip.zip")
    with tarfile.open(root / "Source.tar.gz", "w:gz") as tar:
        for name in content:
            tar.add(source / name, arcname=name)
    job("convert", root / "Source.tar.gz", root / "Stream.zip")
    for path in ["Roundtrip.zip", "Stream.zip"]:
        with zipfile.ZipFile(root / path) as z:
            assert {n: z.read(n) for n in z.namelist()} == content
    job("convert", converted, archive, fail=True)
    print("PASS ZIP, 7z, TAR.GZ, no overwrite")
    for ext in ["zip", "7z"]:
        output = root / ("Split." + ext)
        job("pack", source, output, ZYL_MAC_VOLUME="1", ZYL_MAC_SOLID=str(int(ext == "7z")))
        parts = sorted(root.glob(output.name + ".*"))
        assert len(parts) == 3 and parts[0].stat().st_size == 1048576
        output.write_bytes(b"".join(p.read_bytes() for p in parts))
        result = root / ("Read-" + ext)
        job("extract", output, result)
        assert {p.name: p.read_bytes() for p in result.iterdir()} == content
    print("PASS 3 volumes ZIP and solid 7z")
    (source / "Алматы.txt").write_bytes(b"new")
    (source / "remove.txt").unlink()
    (source / "added.txt").write_bytes(b"added")
    plan = root / "Plan"
    plan.mkdir()
    diff = json.loads(job("compare", archive, source, plan))
    assert diff == json.loads(job("audit", source, manifest)), diff
    assert diff["Extra"] == ["added.txt"] and diff["Changed"] == ["Алматы.txt"] and diff["Missing"] == ["remove.txt"]
    (plan / "folder").write_text(str(source))
    (plan / "selection").write_text(json.dumps(dict(Add=diff["Extra"], Replace=diff["Changed"], Delete=[])))
    job("sync", archive, root / "Updated.zip", plan)
    with zipfile.ZipFile(root / "Updated.zip") as z:
        assert z.read("remove.txt") == b"obsolete" and z.read("added.txt") == b"added" and z.read("Алматы.txt") == b"new"
    (source / "added.txt").write_bytes(b"changed after comparison")
    job("sync", archive, root / "Invalid.zip", plan, fail=True)
    assert not (root / "Invalid.zip").exists()
    assert hashlib.sha256(archive.read_bytes()).digest() == before
    assert not list(root.glob(".zyl-job-*"))
    print("PASS selective ZIP sync, source integrity, stale plan rejection")


if __name__ == "__main__":
    core = Path(sys.argv[1]).resolve(strict=True)
    with tempfile.TemporaryDirectory(dir=Path.cwd() / "build", prefix="formats-") as tmp:
        root = Path(tmp)
        check()
