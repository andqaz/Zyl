"""Собирает автономную справку AppKit для mac_locales.

Компоненты Fluent и навигация общие с WinUI. Статьи, команды и снимки
берутся из ресурсов Mac, переключение языка сохраняет адрес раздела.
"""

import json
import re
import shutil
from html import escape
from pathlib import Path

UNIX = Path(__file__).resolve().parent
MAC = UNIX / "macos"
FLUENT = UNIX.parent / "windows/WinUIPrototype/Help"
NAMES = {"en": "English", "zh": "简体中文", "es": "Español", "fr": "Français",
         "pt": "Português", "ru": "Русский", "de": "Deutsch", "ja": "日本語",
         "ko": "한국어", "it": "Italiano", "kk": "Қазақша"}


def _topics(code, words, articles, ui):
    for key, icon, paragraphs, scene in (
        ("Open", "folder", ("Open",), "archive"),
        ("Create", "folder_zip", ("Create",), "workspace"),
        ("EditMenu", "edit", ("EditMenu", "Drop", "BatchMode"), None),
        ("Operations", "arrow_download", ("Operations", "Hide", "Position"), "floating"),
        ("convert", "archive", ("convert",), None),
        ("compare", "shield_checkmark", ("compare",), None),
        ("Settings", "settings", ("Settings",), "settings"),
    ):
        title = escape(words[key].rstrip("…"))
        body = []
        for paragraph in paragraphs:
            text = f'<p>{escape(articles[paragraph])}</p>'
            if paragraph in ("Hide", "BatchMode"):
                text = f'<fluent-message-bar intent="info">{text}</fluent-message-bar>'
            body.append(text)
        if scene:
            url = f"images/{code}-{scene}.png"
            target = f'href="{url}" target="_blank" rel="noopener"'
            body.append(f'<figure><a {target}><img src="{url}" alt="{title}"></a>'
                        f'<figcaption><fluent-anchor-button appearance="transparent" {target}>'
                        f'{ui["zoom"]}</fluent-anchor-button></figcaption></figure>')
        yield key, icon, title, "\n".join(body)

    shortcuts = (("Open", "⌘O"), ("Create", "⌘N"), ("Back", "⌘["), ("Forward", "⌘]"),
                 ("Up", "⌘↑"), ("OpenSelection", "⌘↓"), ("Search", "⌘F"), ("CopyPath", "⌥⌘C"),
                 ("Sidebar", "⌃⌘S"), ("InspectorMenu", "⌥⌘I"), ("Settings", "⌘,"))
    rows = (f'<div><dt><kbd>{keys}</kbd></dt><dd>{escape(words[label])}</dd></div>'
            for label, keys in shortcuts)
    yield "keys", "keyboard", ui["keys"], "<dl>" + "".join(rows) + "</dl>"

    # Команды ядра и форматы уже описаны в общих Unix-руководствах.
    source = UNIX / f"help/{code}.html"
    if source.exists():
        main = source.read_text(encoding="utf8").split("</main>", 1)[0]
        for index, (title, body) in enumerate(re.findall(r"<h2>(.*?)</h2>(.*?)(?=<h2>|$)", main, re.S)):
            if "<ul>" in body or "<pre>" in body:
                yield f"ref{index}", "hard_drive" if "<ul>" in body else "book_open", title, body


def _page(code, ui, topics):
    options = "".join(f'<fluent-option value="{key}.html"{" selected" if code == key else ""}>'
                      f'{name}</fluent-option>' for key, name in NAMES.items())
    links = [f'<a href="#{key}" data-icon="{icon}">{title}</a>' for key, icon, title, _ in topics]
    html = [f'''<!doctype html>
<html lang="{code}"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'self' file:; img-src 'self' file:; style-src 'self' file: 'unsafe-inline'; connect-src 'none'">
<title>Zyl · {ui["title"]} · macOS</title><link rel="stylesheet" href="help.css">
<link rel="stylesheet" href="mac.css"><script src="fluent.min.js" defer></script><script src="help.js" defer></script></head>
<body><header><strong><img src="images/zyl.png" width="32" height="32" alt="">Zyl</strong><b>{ui["title"]}</b>
<div class="language"><fluent-dropdown aria-label="{ui["language"]}"><fluent-listbox>{options}</fluent-listbox></fluent-dropdown></div></header>
<div class="layout"><aside><fluent-text-input type="search" placeholder="{ui["search"]}" aria-label="{ui["search"]}"></fluent-text-input>
<h2>{ui["contents"]}</h2><nav aria-label="{ui["contents"]}">{"".join(links)}</nav></aside>
<main><div id="results" hidden aria-live="polite"><h1>{ui["search"]}</h1><p>{ui["empty"]}</p><div></div></div>''']
    for i, (key, _, title, body) in enumerate(topics):
        related = "".join(links[j] for j in (i-1, i+1) if 0 <= j < len(links))
        html.append(f'<article id="{key}"><small>macOS<fluent-badge appearance="tint" color="brand" '
                    f'shape="rounded">{i+1:02} / {len(topics)}</fluent-badge></small><h1>{title}</h1>'
                    f'{body}<fluent-divider></fluent-divider><footer>{related}</footer></article>')
    html.append(f'<a id="top" href="#Open">{ui["top"]}</a></main></div></body></html>')
    return "\n".join(html)


def build_guides(folder: Path, languages: dict) -> None:
    """Записывает страницы и общие ресурсы в Help, прерывая сборку при пропуске перевода или снимка."""
    images = folder / "images"
    images.mkdir(parents=True, exist_ok=True)
    for name in ("help.css", "help.js", "fluent.min.js", "NOTICE.txt"):
        shutil.copyfile(FLUENT / name, folder / name)
    shutil.copyfile(MAC / "help/help.css", folder / "mac.css")
    shutil.copyfile(MAC / "help/zyl.png", images / "zyl.png")
    labels = json.loads((MAC / "locales/guide_ui.json").read_text(encoding="utf8"))
    articles = json.loads((MAC / "locales/guide.json").read_text(encoding="utf8"))
    if languages.keys() != NAMES.keys():
        raise ValueError("Несовпадение языков интерфейса и справки macOS")
    for code, words in languages.items():
        ui = {key: escape(value) for key, value in labels[code].items()}
        page = _page(code, ui, list(_topics(code, words, articles[code], ui)))
        for name in re.findall(r'<img src="images/([a-z]+-[a-z]+\.png)"', page):
            shutil.copyfile(MAC / "help/images" / name, images / name)
        (folder / f"{code}.html").write_text(page, encoding="utf8")
