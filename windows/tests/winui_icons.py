"""Проверяет ассоциации MSIX и привязку всех размеров значков к индексу PRI.

Принимает собранный пакет и XML из MakePri dump. Сравнивает кадры ICO
с PNG побайтно, чтобы выявить случайное масштабирование при упаковке.
"""

import re
import struct
import sys
import zipfile
from pathlib import Path
from xml.etree import ElementTree


def check(package: Path, dump: Path) -> None:
    """Проверяет доступность значков для всех форматов из общего каталога."""
    catalog = Path(__file__).resolve().parents[2] / "shared/formats.inc"
    formats = dict(
        re.findall(
            r'ZYL_FORMAT\("([^"]+)", "([^"]+)"', catalog.read_text(encoding="utf8")
        )
    )
    resources = ElementTree.parse(dump)
    with zipfile.ZipFile(package) as msix:
        doc = ElementTree.fromstring(msix.read("AppxManifest.xml"))
        associations = {}
        for node in doc.findall(".//{*}FileTypeAssociation"):
            for ext in node.findall(".//{*}FileType"):
                associations[ext.text] = node.findtext("{*}Logo")
        for ext, name in formats.items():
            if "." not in ext:
                assert associations["." + ext] == f"Assets\\{name}.png", ext
        total = 0
        for name in set(formats.values()):
            ico = msix.read(f"Assets/{name}.ico")
            count = struct.unpack_from("<H", ico, 4)[0]
            sizes = set()
            for index in range(count):
                width, height, length, offset = struct.unpack_from(
                    "<BB6xII", ico, 6 + 16 * index
                )
                size = width or 256
                assert width == height and size not in sizes
                sizes.add(size)
                target = f"Assets/{name}.targetsize-{size}.png"
                png = msix.read(target)
                assert png == ico[offset : offset + length]
                assert struct.unpack_from(">II", png, 16) == (size, size)
                key = f".//NamedResource[@name='{name}.png']/Candidate[@qualifiers='TargetSize-{size}']/Value"
                assert resources.findtext(key) == target.replace("/", "\\"), target
                total += 1
            assert {
                16,
                20,
                24,
                32,
                40,
                48,
                64,
                80,
                96,
                120,
                128,
                144,
                160,
                192,
                256,
            } <= sizes
        print(f"{len(associations)} associations, {total} PNG frames verified")


if __name__ == "__main__":
    check(Path(sys.argv[1]), Path(sys.argv[2]))
