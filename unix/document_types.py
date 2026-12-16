"""Описывает типы документов Finder и файловых менеджеров Linux.
Берёт расширения и идентификаторы из общего каталога графических интерфейсов.
"""

import shutil
import sys
from pathlib import Path
from xml.etree import ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "shared"))
from file_formats import formats

TYPES = formats()
LINUX_ICONS = ROOT / "unix/linux/icons"
ICON_SIZES = (16, 24, 32, 48, 64, 128, 256, 512)
# В новых версиях shared-mime-info исходные имена остаются псевдонимами.
LINUX_MIME_NAMES = {
    "application/x-cd-image": "application/vnd.efi.iso",
    "application/x-raw-disk-image": "application/vnd.efi.img",
    "application/x-bzip-compressed-tar": "application/x-bzip2-compressed-tar",
}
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
                if f.ext in ("iso", "dmg", "img", "wim")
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
    for size in ICON_SIZES:
        directory = f"{size}x{size}"
        source = LINUX_ICONS / directory
        dest = package / "usr/share/icons/hicolor" / directory
        for category, names in (
            ("apps", ["zyl"]),
            ("mimetypes", ["zyl-" + f.asset.lower() for f in TYPES if f.role != "alias"]),
        ):
            (dest / category).mkdir(parents=True, exist_ok=True)
            for name in names:
                shutil.copy2(source / category / (name + ".png"), dest / category)
        # GTK ищет все варианты имени в Yaru до перехода к hicolor.
        # Регистрируем только собственные имена, не заменяя значки темы.
        if size in (16, 24, 32, 48, 256):
            yaru = package / "usr/share/icons/Yaru" / directory / "mimetypes"
            yaru.mkdir(parents=True, exist_ok=True)
            for image in (dest / "mimetypes").glob("zyl-*.png"):
                link = yaru / image.name
                target = Path("../../../hicolor") / directory / "mimetypes" / image.name
                if not link.is_symlink() or link.readlink() != target:
                    link.symlink_to(target)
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
        if f.mime in LINUX_MIME_NAMES:
            canonical = ET.SubElement(mime, "mime-type", type=LINUX_MIME_NAMES[f.mime])
            ET.SubElement(canonical, "icon", name=icon)
        for row in TYPES:
            if row.mime == f.mime:
                ET.SubElement(entry, "glob", pattern="*." + row.ext)
    dest = package / "usr/share/mime/packages"
    dest.mkdir(parents=True, exist_ok=True)
    ET.ElementTree(mime).write(
        dest / "io.github.andqaz.Zyl.xml", encoding="utf-8", xml_declaration=True
    )
