"""Проверяет различия обычного MSIX и варианта с явным повышением прав.

Читает готовые пакеты без установки. Проверяет манифест, идентичность
основных компонентов и ресурсы системного диалога на всех языках.
"""

import hashlib
import json
import sys
import zipfile
from pathlib import Path
from xml.etree import ElementTree


def check(folder: Path, arch: str) -> None:
    """Проверяет пару одной архитектуры и отклоняет лишние разрешения и пробы."""
    (regular,) = folder.glob(f"Zyl-*-Store-{arch}.msix")
    elevated = regular.with_name(regular.stem + "-Elevation.msix")
    expected = None
    for path in (regular, elevated):
        with zipfile.ZipFile(path) as package:
            assert package.testzip() is None
            root = ElementTree.fromstring(package.read("AppxManifest.xml"))
            identity = root.find("{*}Identity").attrib
            assert identity["Name"] == "55161andkz.Zyl"
            assert identity["ProcessorArchitecture"] == arch
            names = set(package.namelist())
            assert not any(name.endswith("Probe.exe") for name in names)
            assert ("Zyl.Publish.exe" in names) == (path == elevated)
            caps = {entry.attrib["Name"] for entry in root.find("{*}Capabilities")}
            assert caps == (
                {"runFullTrust", "allowElevation"}
                if path == elevated
                else {"runFullTrust"}
            )
            languages = {
                Path(name).stem
                for name in names
                if name.startswith("Languages/") and name.endswith(".json")
            }
            assert languages == {
                "en",
                "ru",
                "kk",
                "es",
                "de",
                "fr",
                "pt",
                "it",
                "zh",
                "ja",
                "ko",
            }
            for lang in languages:
                assert json.loads(package.read(f"Languages/{lang}.json"))[
                    "ChooseWritableFolder"
                ]
            binaries = {
                name: hashlib.sha256(package.read(name)).hexdigest()
                for name in ("Zyl.Desktop.exe", "zyl.exe", "zyl-core.dll")
            }
            if expected is None:
                expected = identity, binaries
            assert expected == (identity, binaries)
            print("PASS", path.name, sorted(caps), len(languages))


if __name__ == "__main__":
    for architecture in ("x64", "arm64"):
        check(Path(sys.argv[1]), architecture)
