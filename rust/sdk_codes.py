"""Проверяет коды отказа JSON-транспорта Rust на отдельном дереве.
Не пишет запросы, пароли или содержимое извлечённых файлов в отчёт.
"""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from stress import sha


def check(base, engine):
    """Сравнивает код и статус процесса и проверяет отсутствие частичных файлов."""
    result = dict(engine=sha(engine), checks=[], ok=False)
    try:
        with tempfile.TemporaryDirectory(dir=base) as tmp:
            root = Path(tmp)
            source = root / "input"
            source.mkdir()
            (source / "data.txt").write_text("ok", encoding="utf8")
            archive = root / "data.zyl"

            def call(operation, expected, **kwargs):
                request = dict(archive=str(archive), operation=operation, **kwargs)
                proc = subprocess.run([engine], input=json.dumps(request).encode(),
                                      capture_output=True, timeout=30)
                code = proc.stderr.partition(b":")[0].decode() if proc.returncode else "ok"
                result["checks"].append(dict(operation=operation, expected=expected, actual=code))
                if code != expected or proc.returncode != int(expected != "ok"):
                    raise ValueError((operation, expected, code))

            call("verify", "not_found")
            call("create", "invalid", source=str(source), options={"level": 10})
            for options in ({"volumeBytes": 5}, {"level": 0, "solid": True}, {"binary": True}):
                call("create", "invalid", source=str(source), options=options)
            call("create", "ok", source=str(source))
            call("protect", "invalid", target=str(root / "bad.rec"), parity=5)
            call("read", "invalid", member="data.txt", offset=2**64-1, length=2)
            call("convert", "invalid", target=str(root / "bad.zip"), options={"level": 11})
            call("convert", "ok", target=str(root / "converted.zip"))
            call("create", "exists", source=str(source))
            call("read", "not_found", member="absent", length=1)
            call("read", "invalid", member="data.txt", length=67108865)
            call("extract", "not_found", target=str(root / "out"), names=["absent"])
            if (root / "out").exists():
                raise ValueError("missing selection published")
            archive.write_bytes(b"invalid!" * 24)
            call("verify", "corrupt")
            call("list", "corrupt")
            archive = root / "protected.zyl"
            call("create", "ok", source=str(source), password="test")
            call("verify", "authentication")
            call("verify", "authentication", password="incorrect")
            call("verify", "ok", password="test")
        result["ok"] = True
    finally:
        (base / "sdk-codes.json").write_text(json.dumps(result, indent=2), encoding="utf8")


if __name__ == "__main__":
    check(*(Path(arg).resolve() for arg in sys.argv[1:]))
