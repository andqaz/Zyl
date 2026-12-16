"""Готовит ресурсы AppKit и служб Finder из общих переводов Zyl.

Сборщик и тестовое приложение используют один набор ключей. Словари WinUI
читаются только при сборке, сеть и интерпретатор на компьютере не нужны.
"""

import json
import re
import sys
from pathlib import Path

from mac_guide import build_guides

ROOT = Path(__file__).resolve().parents[1]
MAC = ROOT / "unix/macos"
WIN = ROOT / "windows"
CODES = ("en", "zh", "es", "fr", "pt", "ru", "de", "ja", "ko", "it", "kk")
LOCALIZATIONS = ["zh-Hans" if code == "zh" else code for code in CODES]


def load(path):
    """Читает UTF-8 JSON, включая файлы с BOM из Windows."""
    return json.loads(path.read_text(encoding="utf-8-sig"))


def translations():
    """Проверяет все словари и возвращает готовые переводы по коду языка."""
    aliases = load(MAC / "locales/shared.json")
    native = load(MAC / "locales/native.json")
    native.update(load(MAC / "locales/menu.json"))
    overrides = load(MAC / "locales/overrides.json")
    result = {}
    sources = "\n".join(path.read_text(encoding="utf8") for path in MAC.glob("*")
                        if path.suffix in (".inc", ".m"))
    required = set(re.findall(r'(?:word:|_word\(|word\()@"(\w+)"', sources))
    required.update(load(WIN / "Zyl.Desktop/Languages/en.json"))
    for code in CODES:
        base = "Zyl.Desktop" if code in ("en", "ru", "kk") else "WinUIPrototype"
        words = load(WIN / base / "Languages" / f"{code}.json")
        shared = load(WIN / "WinUIPrototype/Strings" / f"{code}.json")
        words.update({key: shared[source] for key, source in aliases.items()})
        words.update({key: values[code] for key, values in native.items()})
        if overrides[code].keys() - words.keys():
            raise ValueError(f"Unknown override: {code}")
        words.update(overrides[code])
        missing = sorted(key for key in required | set(words) if not words.get(key, "").strip())
        if missing:
            raise ValueError(f"{code}: {missing}")
        result[code] = words
    return result


def build_languages(resources):
    """Записывает компактные словари и локализованные названия служб Finder."""
    folder = resources / "Languages"
    folder.mkdir(parents=True, exist_ok=True)
    services = {"View in Zyl": "BrowseVerb", "Extract with Zyl": "ExtractVerb",
                "Compress with Zyl": "CreateVerb"}
    languages = translations()
    build_guides(resources / "Help", languages)
    permissions = load(MAC / "locales/permissions.json")
    for code, words in languages.items():
        (folder / f"{code}.json").write_text(
            json.dumps(words, ensure_ascii=False, separators=(",", ":")), encoding="utf8")
        lproj = resources / (("zh-Hans" if code == "zh" else code) + ".lproj")
        lproj.mkdir(exist_ok=True)
        labels = "".join(f'"{name}" = {json.dumps(words[key], ensure_ascii=False)};\n'
                         for name, key in services.items())
        (lproj / "ServicesMenu.strings").write_text(labels, encoding="utf8")
        usage = json.dumps(permissions[code], ensure_ascii=False)
        info = "".join(f'"NS{location}FolderUsageDescription" = {usage};\n'
                       for location in ("Downloads", "Documents", "Desktop"))
        (lproj / "InfoPlist.strings").write_text(info, encoding="utf8")


if __name__ == "__main__":
    build_languages(Path(sys.argv[1]))
