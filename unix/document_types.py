"""Описывает типы документов Finder и файловых менеджеров Linux.
Берёт расширения и идентификаторы из общего каталога графических интерфейсов.
"""

from pathlib import Path
import shutil
import sys
from xml.etree import ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "shared"))
from file_formats import formats  # noqa: E402

TYPES = formats()
ASSETS = ROOT / "windows/Zyl.Desktop/Assets"
DOCUMENTS = ROOT / "unix/icons/documents"


def mac_documents(resources):
    """Устанавливает ICNS и возвращает объявления Launch Services для Info.plist."""
    declarations, documents = [], []
    for f in TYPES:
        if f.role == "alias":
            continue
        shutil.copy2(DOCUMENTS / (f.asset + ".icns"), resources)
        declarations.append(
            {
                "UTTypeIdentifier": f.uti,
                "UTTypeConformsTo": ["public.data"]
                if f.ext in ("iso", "dmg")
                else ["public.archive"],
                "UTTypeTagSpecification": {
                    "public.filename-extension": [
                        row.ext for row in TYPES if row.uti == f.uti
                    ],
                    "public.mime-type": f.mime,
                },
            }
        )
        documents.append(
            {
                "CFBundleTypeName": f.ext.upper(),
                "CFBundleTypeRole": "Editor" if f.role == "edit" else "Viewer",
                "LSHandlerRank": "Alternate",
                "LSItemContentTypes": [f.uti],
                "CFBundleTypeIconFile": f.asset + ".icns",
            }
        )
    return {
        "UTImportedTypeDeclarations": declarations,
        "CFBundleDocumentTypes": documents,
    }


def linux_documents(package):
    """Устанавливает MIME-маски и значки с разными уровнями детализации."""
    mime = ET.Element(
        "mime-info", xmlns="http://www.freedesktop.org/standards/shared-mime-info"
    )
    for f in TYPES:
        if f.role == "alias":
            continue
        entry = ET.SubElement(mime, "mime-type", type=f.mime)
        ET.SubElement(entry, "comment").text = f.ext.upper()
        icon = "zyl-" + f.asset.lower()
        ET.SubElement(entry, "icon", name=icon)
        for row in TYPES:
            if row.mime == f.mime:
                ET.SubElement(entry, "glob", pattern="*." + row.ext)
        for size in (16, 32, 256):
            dest = package / f"usr/share/icons/hicolor/{size}x{size}/mimetypes"
            dest.mkdir(parents=True, exist_ok=True)
            source = (
                ASSETS / (f.asset + ".png")
                if size == 256
                else DOCUMENTS / f"{f.asset}-{size}.png"
            )
            shutil.copy2(source, dest / (icon + ".png"))
    dest = package / "usr/share/mime/packages"
    dest.mkdir(parents=True, exist_ok=True)
    ET.ElementTree(mime).write(
        dest / "io.github.andqaz.Zyl.xml", encoding="utf-8", xml_declaration=True
    )
