"""Проверка транзакций через протокол нативных окон, включая отмену после начала работы."""

import hashlib
import json
import os
import subprocess
import tempfile
from pathlib import Path


def check_batch(core, run):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        source = root / "source"
        source.mkdir()
        for name in ["удалить.txt", "старое.txt", "замена.txt", "нетронутый.txt"]:
            (source / name).write_text(name, encoding="utf-8")
        folder = source / "Каталог"
        folder.mkdir()
        (folder / "Бала.txt").write_bytes(b"folder")
        replacement = root / "new"
        replacement.write_bytes(b"updated")
        manifest = root / "plan.json"
        changes = [
            {"op": "add", "name": "қосу.txt", "target": str(replacement)},
            {"op": "replace", "name": "замена.txt", "target": str(replacement)},
            {"op": "rename", "name": "старое.txt", "target": "новое.txt"},
            {"op": "rename", "name": "Каталог", "target": "Папка"},
            {"op": "delete", "name": "удалить.txt"},
        ]
        # Enough real encrypted data to cancel while verification is still running.
        (source / "large").write_bytes(os.urandom(5 << 20))
        for fmt in ["zip", "7z"]:
            archive = root / ("sample." + fmt)
            password = "zyl-test"
            run("pack", source, archive, password=password)
            manifest.write_text(json.dumps(changes), encoding="utf-8")
            original = hashlib.sha256(archive.read_bytes()).digest()
            run("batch", archive, manifest, password="wrong", success=False)
            assert hashlib.sha256(archive.read_bytes()).digest() == original
            with subprocess.Popen(
                [core, "desktop-job", "batch", archive, manifest],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
            ) as job:
                job.stdin.write((password + "\n").encode())
                job.stdin.flush()
                for line in job.stdout:
                    if line.startswith(b"PROGRESS ") and int(line.split()[1]) >= 35:
                        break
                else:
                    raise AssertionError("save finished before cancellation")
                job.stdin.close()
                assert job.wait(15) != 0
            assert not list(root.glob(".zyl-job-*"))
            assert hashlib.sha256(archive.read_bytes()).digest() == original
            log = run("batch", archive, manifest, password=password)
            percentages = [
                int(s.split()[1])
                for s in log.splitlines()
                if s.startswith(b"PROGRESS ")
            ]
            assert percentages == sorted(percentages) and percentages[-1] == 100
            assert any(0 < value < 100 for value in percentages)
            run("test", archive, password=password)
            rows = json.loads(run("catalog", archive, password=password))
            names = {r["Name"].rstrip("/") for r in rows}
            assert {
                "Папка/Бала.txt",
                "новое.txt",
                "нетронутый.txt",
                "қосу.txt",
                "замена.txt",
            } <= names
            assert not {"Каталог/Бала.txt", "старое.txt", "удалить.txt"} & names
            edits = [
                {"op": "copy", "name": "Папка", "target": "Вторая/Копия"},
                {"op": "rename", "name": "нетронутый.txt", "target": "Вторая/перенос.txt"},
                {"op": "folder", "name": "Пустая"},
                {"op": "file", "name": "Новый.txt"},
            ]
            manifest.write_text(json.dumps(edits), encoding="utf-8")
            run("batch", archive, manifest, password=password)
            run("test", archive, password=password)
            rows = json.loads(run("catalog", archive, password=password))
            names = {r["Name"].rstrip("/") for r in rows}
            assert {"Вторая/Копия/Бала.txt", "Вторая/перенос.txt", "Пустая", "Новый.txt"} <= names
            assert "нетронутый.txt" not in names
            before = hashlib.sha256(archive.read_bytes()).digest()
            for target in ("Папка/Внутри", "../outside", "Вторая", "Новый.txt/child"):
                invalid = [{"op": "copy", "name": "Папка", "target": target}]
                manifest.write_text(json.dumps(invalid), encoding="utf-8")
                run("batch", archive, manifest, password=password, success=False)
                assert hashlib.sha256(archive.read_bytes()).digest() == before
            for i, (name, expected) in enumerate(
                [
                    ("қосу.txt", b"updated"),
                    ("замена.txt", b"updated"),
                    ("Папка/Бала.txt", b"folder"),
                    ("Вторая/Копия/Бала.txt", b"folder"),
                    ("новое.txt", "старое.txt".encode()),
                ]
            ):
                target = root / f"read-{fmt}-{i}"
                run(
                    "save-entry", archive, target, name, password="wrong", success=False
                )
                run("save-entry", archive, target, name, password=password)
                assert target.read_bytes() == expected
            print(
                f"{fmt}: encrypted batch, progress, cancel, original hash and contents verified",
                flush=True,
            )
