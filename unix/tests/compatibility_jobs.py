"""Проверяет имена старых зашифрованных ZIP и каталог ZIP64 с 65536 записями."""

import json
import os
import subprocess
import tempfile
import zipfile
from pathlib import Path
from unittest.mock import patch


def check_compatibility(core, run):
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        codec = core.with_name("7zz")
        names = ["Привет.txt", "Каталог/Документ.txt", "Сосед.txt"]
        aliases = ["AAAAAA.txt", "BBBBBBB/CCCCCCCC.txt", "DDDDD.txt"]
        for i, alias in enumerate(aliases):
            file = root / alias
            file.parent.mkdir(exist_ok=True)
            file.write_bytes(bytes([40 + i]))
        for cp, method in [(866, "ZipCrypto"), (1251, "AES256")]:
            archive = root / f"legacy-{cp}.zip"
            subprocess.run(
                [codec, "a", "-tzip", "-pfixture", "-mem=" + method, archive, *aliases],
                cwd=root,
                check=True,
                stdout=subprocess.DEVNULL,
            )
            raw = archive.read_bytes()
            for name, alias in zip(names, aliases):
                assert raw.count(alias.encode()) == 2
                raw = raw.replace(alias.encode(), name.encode(f"cp{cp}"))
            archive.write_bytes(raw)
            rows = json.loads(run("catalog", archive, password="fixture"))
            assert rows[0]["AutoEncoding"] == f"CP{cp}", rows
            # Второй том не содержит сигнатуру ZIP. Проверяем, что явное
            # указание кодировки действует и для него, включая просмотр.
            first = root / f"legacy-{cp}.zip.001"
            second = root / f"legacy-{cp}.zip.002"
            boundary = (len(raw) + 1) // 2
            first.write_bytes(raw[:boundary])
            second.write_bytes(raw[boundary:])
            with patch.dict(os.environ, ZYL_ENCODING=str(1251 if cp == 866 else 866)):
                wrong = json.loads(run("catalog", second, password="fixture"))
                assert names[0] not in [row["Name"] for row in wrong], wrong
            with patch.dict(os.environ, ZYL_ENCODING=str(cp)):
                correct = json.loads(run("catalog", second, password="fixture"))
                assert names[0] in [row["Name"] for row in correct], correct
                saved = root / f"split-{cp}"
                run("save-entry", second, saved, names[0], password="fixture")
                assert saved.read_bytes() == b"("
            print("PASS encrypted split ZIP encoding", cp, flush=True)
            dest = root / f"selected-{cp}"
            dest.mkdir()
            plan = root / "plan"
            plan.write_text(json.dumps([{"Name": names[1]}]))
            run("selection", archive, dest, plan, password="fixture")
            assert (dest / names[1]).read_bytes() == b")"
            single = root / f"single-{cp}"
            run("save-entry", archive, single, names[0], password="fixture")
            assert single.read_bytes() == b"("
            dest = root / f"full-{cp}"
            run("extract", archive, dest, password="fixture")
            assert (dest / names[2]).read_bytes() == b"*"
            plan.write_text(
                json.dumps([{"op": "rename", "name": names[0], "target": "Письмо.txt"}])
            )
            run("batch", archive, plan, password="fixture")
            renamed = root / f"renamed-{cp}"
            run("save-entry", archive, renamed, "Письмо.txt", password="fixture")
            assert renamed.read_bytes() == b"("
        archive = root / "entries.zip"
        with zipfile.ZipFile(archive, "w", allowZip64=True) as z:
            for i in range(65536):
                z.writestr(f"{i:05}", b"")
        assert b"PK\x06\x06" in archive.read_bytes()
        plan = root / "zip64-plan.json"
        plan.write_text(
            json.dumps([{"op": "rename", "name": "65535", "target": "последний"}])
        )
        run("batch", archive, plan)
        with zipfile.ZipFile(archive) as z:
            assert len(z.infolist()) == 65536 and z.read("последний") == b""
        print("Legacy names, encrypted selected and full extraction, ZIP64 catalog OK")
