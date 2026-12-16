"""Проверяет локальную справку и словари внутри распакованной сборки WinUI.

Сверяет идентификаторы, подстановки и локальные ресурсы без доступа к сети.
"""

import json
import re
from pathlib import Path


def check_help(root: Path) -> None:
    """Проверяет связность всех языковых версий и наличие снимков интерфейса."""
    languages = {file.stem for file in (root / "Strings").glob("*.json")}
    hints = {
        label
        for layout in root.glob("*.xaml")
        if layout.is_file()
        for label in re.findall(r'ToolTipService.ToolTip="([^"]+)"', layout.read_text(encoding="utf-8-sig"))
    }
    assert {"en", "ru", "kk", "es", "fr", "it", "de", "pt", "zh", "ja", "ko"} <= languages
    for folder in ("Languages", "Strings"):
        base = json.loads((root / folder / "en.json").read_text(encoding="utf-8-sig"))
        for language in languages:
            file = root / folder / f"{language}.json"
            words = json.loads(file.read_text(encoding="utf-8-sig"))
            assert base.keys() == words.keys(), file
            if folder == "Strings":
                assert hints <= words.keys(), (file, hints - words.keys())
            for key, value in words.items():
                assert value.strip(), (file, key)
                args = r"\{\d+\}"
                assert sorted(re.findall(args, base[key])) == sorted(
                    re.findall(args, value)
                ), (file, key)
    help_dir = root / "Help"
    for language in languages:
        page = (help_dir / f"{language}.html").read_text(encoding="utf-8")
        assert '<script src="fluent.min.js" defer>' in page
        assert page.count("<fluent-badge ") == 13
        assert "<fluent-text-input " in page and "<fluent-dropdown " in page
        assert f'<html lang="{language}">' in page
        assert set(re.findall(r'<fluent-option value="(\w+)\.html"', page)) == languages
        ids = re.findall(r'<article id="(\w+)"', page)
        assert len(ids) == len(set(ids)) == 13 and "operations" in ids
        assert set(re.findall(r'href="#(\w+)"', page)) == set(ids)
        for url in re.findall(r'(?:href|src)="([^"#]+)"', page):
            assert (help_dir / url).is_file(), url
        for scene in ("browse", "create", "settings", "panel"):
            name = f"images/{language}-{scene}.webp"
            assert name in page
            assert (help_dir / name).read_bytes()[8:12] == b"WEBP"
    print(f"Offline help OK ({len(languages)} languages)")
