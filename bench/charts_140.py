"""Строит графики и таблицы версии 1.4.0 по итогам release_matrix.py.

Включает только полностью проверенные серии. Масштаб столбцов общий
в пределах диаграммы. Неподдерживаемые команды не получают нулевое время.
"""
import json
from pathlib import Path
from statistics import median

ROOT = Path(__file__).parent
TOOLS = ("zyl", "7z", "tar")
LABELS = ("Zyl 1.4.0", "7-Zip 26.06", "Windows tar 3.8.9")
COLORS = ("#ffbf84", "#83b5ff", "#bca8fb")


def _values(rows, ext, operation):
    values = []
    for tool in TOOLS:
        group = [r for r in rows if (r["ext"], r["tool"], r["operation"]) ==
                 (ext, tool, operation)]
        if not group or all("error" in r for r in group):
            values.append(None)
        elif len(group) == 3 and all(r.get("ok") for r in group):
            values.append(median(r["ms"] for r in group))
        else:
            raise ValueError(group)
    return values


def _chart(data, name, count):
    height = 62 + len(data) * 78
    width = 900
    limit = max(v for series in data.values() for v in series[:count] if v)
    parts = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}" width="{width}" height="{height}">',
             '<rect width="100%" height="100%" rx="12" fill="#101523"/>',
             '<g font-family="Segoe UI,Arial,sans-serif" font-size="17" fill="#f2f5ff">']
    for i in range(count):
        x = 144 + i * 203
        parts.append(f'<rect x="{x}" y="20" width="14" height="14" rx="3" fill="{COLORS[i]}"/>')
        parts.append(f'<text x="{x+22}" y="33">{LABELS[i]}</text>')
    parts.append('<text x="835" y="33" text-anchor="end">ms</text>')
    for j, (ext, series) in enumerate(data.items()):
        y = 51 + 78 * j
        parts.append(f'<path stroke="#2b344b" d="M20 {y}H880"/>')
        parts.append(f'<text x="22" y="{y+45}" font-weight="600">{ext.upper()}</text>')
        for i, value in enumerate(series[:count]):
            if value is None:
                continue
            length = 635 * value / limit
            top = y + 9 + (3-count)*10 + 21*i
            parts.append(f'<rect x="144" y="{top}" width="{length:.2f}" height="14" rx="3" fill="{COLORS[i]}"/>')
            parts.append(f'<text x="{154+length:.2f}" y="{top+13}">{value:.2f}</text>')
    (ROOT / f"{name}-140.svg").write_text("\n".join(parts + ["</g></svg>\n"]), encoding="utf8")


def _report():
    rows = json.loads((ROOT / "matrix-140.json").read_text(encoding="utf8"))
    report = ["""# Zyl 1.4.0 · Windows x64

[Raw results](matrix-140.json) · [Test script](release_matrix.py) · [Charts](charts_140.py)

Median elapsed time in milliseconds across three runs in rotating order.
Lower is better. A dash indicates no verified result, including unsupported
commands. See the raw data for individual errors. Windows tar is the system
command-line tool, distinct from File Explorer.

256 files in 16 directories, 10,973,696 bytes of text and pseudorandom data.
Single-stream formats use the concatenated bytes. Zyl uses its default CLI
profile, 7-Zip uses level 1 and Windows tar uses its defaults. Compression
ratios differ. Process startup and both 7-Zip stages for compressed TAR are
included. The OS cache was retained and Windows builds ran in the background.
Small differences may reflect system load.

Zyl verified each successful creation. Extraction used the same Zyl archive
for each tool except RAR from RAR.exe, WIM from 7-Zip and IMG from an ISO
fixture. Verification outside the timer compared paths and SHA-256 hashes
or the exact bytes of single streams. Times refer to the 1.4.0 engine before
the final file association and icon changes.
"""]
    for task, title, subset, count in [
        ("pack", "Creation", "zip 7z tar.gz tar.xz tar.bz2 xz bz2", 2),
        ("extract", "Extraction", "zip 7z tar.gz tar.xz tar.bz2 rar iso dmg wim img", 3),
    ]:
        data = {ext: _values(rows, ext, task) for ext in dict.fromkeys(r["ext"] for r in rows)}
        _chart({e: data[e] for e in subset.split()}, task, count)
        report.extend([f"## {title} · ms\n", "| Format | " + " | ".join(LABELS) + " |", "|---|---:|---:|---:|"])
        for ext, series in data.items():
            cells = ["—" if v is None else f"{v:.2f}" for v in series]
            report.append(f"| {ext.upper()} | " + " | ".join(cells) + " |")
        report.append("")
    (ROOT / "matrix-140.md").write_text("\n".join(report), encoding="utf8")


if __name__ == "__main__":
    _report()
