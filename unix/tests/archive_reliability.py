"""Проверяет desktop-job Linux и macOS на изолированных архивах.

Передаёт пароль через канал управления. Сверяет SHA-256 и отсутствие
частичных результатов, включая отказы в доступе. Запускать обычным пользователем.
"""

import hashlib
import json
import os
import platform
import random
import resource
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

core = Path(sys.argv[1]).resolve(strict=True)
failed = []


def digest(path):
    """Возвращает SHA-256 небольшого тестового файла."""
    return hashlib.sha256(path.read_bytes()).hexdigest()


def job(*args, password="", fail=False, **options):
    """Ожидает задачу с открытым stdin, проверяет код завершения и возвращает журнал."""
    env = dict(os.environ, ZYL_ROOT="UseArchiveName", TMPDIR=str(root))
    env.update(options)
    with (
        tempfile.TemporaryFile(dir=root) as log,
        subprocess.Popen(
            [core, "desktop-job", *args],
            stdin=subprocess.PIPE,
            stdout=log,
            stderr=log,
            env=env,
        ) as proc,
    ):
        proc.stdin.write((password + "\n").encode())
        proc.stdin.flush()
        try:
            rc = proc.wait(timeout=30)
        except subprocess.TimeoutExpired:
            proc.stdin.close()
            proc.wait(timeout=10)
            raise
        log.seek(0)
        text = log.read().decode(errors="replace")
    assert rc >= 0 and bool(rc) == fail, (args[0], rc, text[-350:])
    return text


def case(name, run):
    """Продолжает независимые проверки после ошибки и регистрирует её в отчёте."""
    try:
        run()
    except (AssertionError, OSError, ValueError, subprocess.SubprocessError) as error:
        print("FAIL", name, repr(error), flush=True)
        failed.append(name)
    else:
        print("PASS", name, flush=True)


def check_format(ext, protected):
    """Читает тома непосредственно с диска без ручной склейки."""
    secret = "Zyl-fixture-97" if protected else ""
    base = root / (("Secret." if protected else "Plain.") + ext)
    job("pack", source, base, password=secret, ZYL_MAC_VERIFY="1")
    if protected:
        wrong = root / ("reject-" + ext)
        job("extract", base, wrong, password="incorrect", fail=True)
        assert not wrong.exists()
    job("test", base, password=secret)
    dest = root / ("out-" + base.name)
    job("extract", base, dest, password=secret)
    assert snapshot(dest) == expected
    series = root / ("Split-" + base.name)
    job("pack", source, series, password=secret, ZYL_MAC_VOLUME="1", ZYL_MAC_VERIFY="1")
    parts = sorted(root.glob(series.name + ".*"))
    assert len(parts) == 3 and parts[0].stat().st_size == 1048576
    before = [digest(p) for p in parts]
    print("VOLUMES", series.name, [p.stat().st_size for p in parts], before)
    for index in (0, 1):
        part = parts[index]
        out = root / ("out-" + part.name)

        def read(part=part, out=out):
            job("extract", part, out, password=secret)
            assert snapshot(out) == expected

        def selected(part=part):
            target = root / ("selection-" + part.name)
            target.mkdir()
            job("selection", part, target, plan, password=secret)
            assert snapshot(target) == {"Note.txt": expected["Note.txt"]}

        def preview(part=part):
            catalog = json.loads(job("catalog", part, password=secret))
            assert {e["Name"] for e in catalog} == set(expected)
            target = root / ("note-" + part.name)
            job("save-entry", part, target, "Note.txt", password=secret)
            assert digest(target) == expected["Note.txt"]

        case("catalog and preview " + part.name, preview)
        case("extract " + part.name, read)
        case("test " + part.name, lambda part=part: job("test", part, password=secret))
        case("selection " + part.name, selected)
    hidden = root / "missing"
    parts[1].rename(hidden)
    try:
        lost = root / ("lost-" + base.name)
        job("extract", parts[0], lost, password=secret, fail=True)
        assert not lost.exists()
        job("test", parts[0], password=secret, fail=True)
    finally:
        hidden.rename(parts[1])
    assert before == [digest(p) for p in parts]


def visible_headers():
    """Проверяет запрос пароля 7z при открытом списке и зашифрованных данных."""
    archive = root / "Visible.7z"
    subprocess.run(
        [
            core.with_name("7zz"),
            "a",
            "-t7z",
            "-mhe=off",
            "-pSample97",
            archive,
            "Report.bin",
        ],
        cwd=source,
        check=True,
        stdout=subprocess.DEVNULL,
        timeout=20,
    )
    out = root / "visible"
    assert json.loads(job("catalog", archive))[0]["Name"] == "Report.bin"
    prompt = job("extract", archive, out, fail=True).lower()
    assert not out.exists() and ("encrypted" in prompt or "password" in prompt), prompt
    job("extract", archive, out, password="Sample97")
    assert snapshot(out) == {"Report.bin": expected["Report.bin"]}


def recovery():
    """Повреждает данные одной записи и удаляет центральный каталог тестовой копии."""
    damaged = root / "Broken.zip"
    with zipfile.ZipFile(damaged, "w") as archive:
        archive.writestr("Before.txt", b"before")
        archive.writestr("Bad.txt", b"intentionally-broken")
        archive.writestr("After.txt", b"after")
    raw = damaged.read_bytes().split(b"PK\x01\x02", 1)[0]
    damaged.write_bytes(raw.replace(b"intentionally", b"INTENTIONALLY"))
    original = digest(damaged)
    fixed = root / "Fixed.zip"
    report = job("repair", damaged, fixed)
    assert "RECOVERED 2" in report, report
    with zipfile.ZipFile(fixed) as archive:
        assert archive.testzip() is None and set(archive.namelist()) == {
            "Before.txt",
            "After.txt",
        }
        assert (
            archive.read("Before.txt") == b"before"
            and archive.read("After.txt") == b"after"
        )
    assert original == digest(damaged)
    empty = root / "Unrecoverable.zip"
    empty.write_bytes(b"not a zip")
    job("repair", empty, root / "empty.zip", fail=True)
    assert not (root / "empty.zip").exists()
    print("REPAIR", report.strip(), original, digest(fixed))


def denied():
    """Снимает права записи только на время проверки собственного подкаталога."""
    locked = root / "locked"
    locked.mkdir()
    archive = root / "readonly.zip"
    job("pack", source, archive)
    locked.chmod(0o555)
    try:
        for mode in ("pack", "extract", "selection", "repair"):
            args = [source if mode == "pack" else archive, locked / "target.zip"]
            if mode == "selection":
                args = [archive, locked, plan]
            error = job(mode, *args, fail=True)
            print("DENIED", mode, error.strip()[:160])
            assert not list(locked.iterdir())
            if os.getenv("ZYL_REQUIRE_DENIED"):
                assert "ZYL_DESTINATION_DENIED" in error, mode
    finally:
        locked.chmod(0o755)
    job("extract", archive, root / "retry")
    assert snapshot(root / "retry") == expected


def snapshot(folder):
    """Сравнивает все восстановленные файлы по относительным путям и содержимому."""
    return {
        str(f.relative_to(folder)): digest(f) for f in folder.rglob("*") if f.is_file()
    }


assert os.geteuid() != 0
build = Path("build").resolve(strict=True)
start = time.monotonic()
with tempfile.TemporaryDirectory(dir=build, prefix="archive-check-") as tmp:
    root = Path(tmp)
    assert root.parent == build and root.resolve() == root
    source = root / "Source"
    source.mkdir()
    (source / "Note.txt").write_bytes(b"Zyl")
    (source / "Report.bin").write_bytes(random.Random(180).randbytes(2300000))
    plan = root / "plan.json"
    plan.write_text(json.dumps([{"op": "extract", "name": "Note.txt"}]))
    expected = snapshot(source)
    print(
        platform.platform(),
        platform.machine(),
        os.cpu_count(),
        core,
        digest(core),
        expected,
    )
    for fmt in ("zip", "7z"):
        for protected in (False, True):
            case(
                f"{fmt} encrypted={protected}",
                lambda fmt=fmt, protected=protected: check_format(fmt, protected),
            )
    case("visible 7z headers and encrypted payload", visible_headers)
    case("recovery", recovery)
    case("denied", denied)
    assert not list(root.glob(".zyl-*"))
    print(
        "seconds",
        round(time.monotonic() - start, 3),
        "maxrss",
        resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss,
        "failures",
        failed,
    )
assert not root.exists()
sys.exit(bool(failed))
