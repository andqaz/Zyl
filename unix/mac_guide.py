"""Собирает автономную справку AppKit и GTK для нативных пакетов Zyl.

Компоненты Fluent и навигация общие с WinUI. Статьи, команды и снимки
берутся из ресурсов каждой платформы, переключение языка сохраняет адрес раздела.
"""

import json
import re
import shutil
from html import escape
from pathlib import Path

UNIX = Path(__file__).resolve().parent
MAC = UNIX / "macos"
FLUENT = UNIX.parent / "windows/WinUIPrototype/Help"
NAMES = {
    "en": "English",
    "zh": "简体中文",
    "es": "Español",
    "fr": "Français",
    "pt": "Português",
    "ru": "Русский",
    "de": "Deutsch",
    "ja": "日本語",
    "ko": "한국어",
    "it": "Italiano",
    "kk": "Қазақша",
}


MAC_TOPICS = (
    ("Open", "folder", ("Open",), "archive"),
    ("Create", "folder_zip", ("Create",), "workspace"),
    ("EditMenu", "edit", ("EditMenu", "Drop", "BatchMode"), None),
    ("Operations", "arrow_download", ("Operations", "Hide", "Position"), "floating"),
    ("convert", "archive", ("convert",), None),
    ("compare", "shield_checkmark", ("compare",), None),
    ("Settings", "settings", ("Settings",), "settings"),
)
LINUX_TOPICS = (
    ("Open", "folder", ("Open",), "archive"),
    ("SearchShort", "document_search", ("SearchScope", "SearchHint"), None),
    ("Preview", "document_search", ("Preview",), "preview"),
    ("Create", "folder_zip", ("Create", "Draft"), "create"),
    ("EditMenu", "edit", ("EditMenu", "Drop", "BatchMode"), None),
    ("Operations", "arrow_download", ("Operations",), "floating"),
    ("convert", "archive", ("convert",), None),
    ("compare", "shield_checkmark", ("compare",), None),
    ("RepairZip", "archive", ("OfferRepair",), None),
    ("Settings", "settings", ("Settings",), "settings"),
)


def _linux_overview(code, words, articles):
    """Собирает обзор GTK из тех же снимков и переводов, что и пошаговые инструкции."""
    yield f'<p class="intro">{escape(articles["Intro"])}</p>'
    for key, scene, paragraph in (
        ("Open", "archive", "Open"),
        ("Preview", "preview", "Preview"),
        ("Create", "create", "Create"),
        ("Operations", "floating", "Operations"),
        ("Settings", "settings", "Settings"),
    ):
        title = escape(words[key].rstrip("…"))
        url = f"images/{code}-{scene}.png"
        yield (
            f'<section class="feature {scene}"><div><h2><a href="#{key}">{title}</a></h2>'
            f'<p>{escape(articles[paragraph])}</p></div>'
            f'<a href="{url}" target="_blank" rel="noopener">'
            f'<img src="{url}" alt="{title}"></a></section>'
        )
        if key == "Open":
            yield f'<fluent-message-bar intent="info"><p>{escape(articles["Drop"])}</p></fluent-message-bar>'


def _topics(code, words, articles, ui, linux):
    if linux:
        yield (
            "Linux",
            "book_open",
            escape(articles["Overview"]),
            "\n".join(_linux_overview(code, words, articles)),
        )
    for key, icon, paragraphs, scene in LINUX_TOPICS if linux else MAC_TOPICS:
        title = escape(words[key].rstrip("…"))
        body = []
        for paragraph in paragraphs:
            text = f"<p>{escape(articles[paragraph])}</p>"
            if paragraph in ("Hide", "BatchMode"):
                text = f'<fluent-message-bar intent="info">{text}</fluent-message-bar>'
            body.append(text)
        if key == "Open":
            commands = ("ExtractSelected", "ExtractAll")
            body.append(
                "<p>"
                + " · ".join(f"<strong>{escape(words[k])}</strong>" for k in commands)
                + "</p>"
            )
        if scene:
            url = f"images/{code}-{scene}.png"
            target = f'href="{url}" target="_blank" rel="noopener"'
            body.append(
                f'<figure><a {target}><img src="{url}" alt="{title}"></a>'
                f'<figcaption><fluent-anchor-button appearance="transparent" {target}>'
                f"{ui['zoom']}</fluent-anchor-button></figcaption></figure>"
            )
        yield key, icon, title, "\n".join(body)

    shortcuts = (
        ("Open", "⌘O"),
        ("Create", "⌘N"),
        ("Back", "⌘["),
        ("Forward", "⌘]"),
        ("Up", "⌘↑"),
        ("OpenSelection", "⌘↓"),
        ("Search", "⌘F"),
        ("CopyPath", "⌥⌘C"),
        ("Sidebar", "⌃⌘S"),
        ("InspectorMenu", "⌥⌘I"),
        ("Settings", "⌘,"),
    )
    if linux:
        shortcuts = (
            ("Open", "Ctrl+O"),
            ("Create", "Ctrl+N"),
            ("Back", "Alt+←"),
            ("Forward", "Alt+→"),
            ("Up", "Alt+↑"),
            ("GoToFolder", "Ctrl+L"),
            ("SearchShort", "Ctrl+F"),
            ("RenameEntry", "F2"),
            ("CopyPath", "Ctrl+Shift+C"),
            ("Save", "Ctrl+S"),
            ("ReloadLocation", "F5"),
            ("Settings", "Ctrl+,"),
            ("HelpGuide", "F1"),
        )
    rows = (
        f"<div><dt><kbd>{keys}</kbd></dt><dd>{escape(words[label])}</dd></div>"
        for label, keys in shortcuts
    )
    yield "keys", "keyboard", ui["keys"], "<dl>" + "".join(rows) + "</dl>"

    if linux:
        from document_types import TYPES

        groups = (
            ("Create", ("pack", "edit")),
            ("Compression", ("single",)),
            ("EditMenu", ("edit",)),
            ("ToolExtract", ("view",)),
        )
        items = ""
        for key, roles in groups:
            extensions = ", ".join(f.ext.upper() for f in TYPES if f.role in roles)
            items += f"<li>{escape(words[key])} · {extensions}</li>"
        yield "formats", "hard_drive", escape(words["Format"]), f"<ul>{items}</ul>"
        commands = (
            "zyl pack -level 5 -- Documents Documents.zip",
            "zyl catalog -- Documents.zip",
            "zyl extract -smart -progress -- Documents.zip Output",
        )
        yield (
            "cli",
            "book_open",
            escape(articles["CLI"]),
            "<pre><code>" + "\n".join(commands) + "</code></pre>",
        )
        return

    # Команды ядра и форматы уже описаны в общих Unix-руководствах.
    source = UNIX / f"help/{code}.html"
    if source.exists():
        main = source.read_text(encoding="utf8").split("</main>", 1)[0]
        for index, (title, body) in enumerate(
            re.findall(r"<h2>(.*?)</h2>(.*?)(?=<h2>|$)", main, re.DOTALL)
        ):
            if "<ul>" in body or "<pre>" in body:
                yield (
                    f"ref{index}",
                    "hard_drive" if "<ul>" in body else "book_open",
                    title,
                    body,
                )


def _page(code, ui, topics, platform):
    options = "".join(
        f'<fluent-option value="{key}.html"{" selected" if code == key else ""}>'
        f"{name}</fluent-option>"
        for key, name in NAMES.items()
    )
    links = [
        f'<a href="#{key}" data-icon="{icon}">{title}</a>'
        for key, icon, title, _ in topics
    ]
    html = [
        f'''<!doctype html>
<html lang="{code}"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'self' file:; img-src 'self' file:; style-src 'self' file: 'unsafe-inline'; connect-src 'none'">
<title>Zyl · {ui["title"]} · {platform}</title><link rel="stylesheet" href="help.css">
<link rel="stylesheet" href="{platform}.css"><script src="fluent.min.js" defer></script><script src="help.js" defer></script></head>
<body><header><strong><img src="images/zyl.png" width="32" height="32" alt="">Zyl</strong><b>{ui["title"]}</b>
<div class="language"><fluent-dropdown aria-label="{ui["language"]}"><fluent-listbox>{options}</fluent-listbox></fluent-dropdown></div></header>
<div class="layout"><aside><fluent-text-input type="search" placeholder="{ui["search"]}" aria-label="{ui["search"]}"></fluent-text-input>
<h2>{ui["contents"]}</h2><nav aria-label="{ui["contents"]}">{"".join(links)}</nav></aside>
<main><div id="results" hidden aria-live="polite"><h1>{ui["search"]}</h1><p>{ui["empty"]}</p><div></div></div>'''
    ]
    for i, (key, _, title, body) in enumerate(topics):
        related = "".join(links[j] for j in (i - 1, i + 1) if 0 <= j < len(links))
        html.append(
            f'<article id="{key}"><small>{platform}<fluent-badge appearance="tint" color="brand" '
            f'shape="rounded">{i + 1:02} / {len(topics)}</fluent-badge></small><h1>{title}</h1>'
            f"{body}<fluent-divider></fluent-divider><footer>{related}</footer></article>"
        )
    html.append(f'<a id="top" href="#Open">{ui["top"]}</a></main></div></body></html>')
    return "\n".join(html)


def build_guides(folder: Path, languages: dict, *, linux: bool = False) -> None:
    """Записывает страницы и общие ресурсы в Help, прерывая сборку при пропуске перевода или снимка."""
    platform = "Linux" if linux else "macOS"
    source = UNIX / "linux/help" if linux else MAC / "help"
    images = folder / "images"
    images.mkdir(parents=True, exist_ok=True)
    for name in ("help.css", "help.js", "fluent.min.js", "NOTICE.txt"):
        shutil.copyfile(FLUENT / name, folder / name)
    shutil.copyfile(source / "help.css", folder / f"{platform}.css")
    icon = (
        UNIX / "linux/icons/64x64/apps/zyl.png"
        if linux
        else MAC / "help/zyl.png"
    )
    shutil.copyfile(icon, images / "zyl.png")
    labels = json.loads((MAC / "locales/guide_ui.json").read_text(encoding="utf8"))
    articles = json.loads((MAC / "locales/guide.json").read_text(encoding="utf8"))
    if linux:
        overrides = json.loads((source / "guide.json").read_text(encoding="utf8"))
        for code, words in languages.items():
            if overrides[code].keys() != overrides["en"].keys() or not all(
                overrides[code].values()
            ):
                raise ValueError(f"Incomplete Linux guide: {code}")
            articles[code].update(
                overrides[code],
                SearchHint=words["SearchHint"],
                OfferRepair=words["OfferRepair"],
            )
    if languages.keys() != NAMES.keys():
        raise ValueError("Несовпадение языков интерфейса и справки")
    for code, words in languages.items():
        ui = {key: escape(value) for key, value in labels[code].items()}
        page = _page(
            code, ui, list(_topics(code, words, articles[code], ui, linux)), platform
        )
        for name in set(re.findall(r'<img src="images/([a-z]+-[a-z]+\.png)"', page)):
            shutil.copyfile(source / "images" / name, images / name)
        (folder / f"{code}.html").write_text(page, encoding="utf8")
