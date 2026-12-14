"""Читает метаданные форматов для генератора значков и системных пакетов."""

import csv
from pathlib import Path
from typing import NamedTuple


class Format(NamedTuple):
    ext: str
    asset: str
    icon: str
    role: str
    mime: str
    uti: str
    hue: str


def formats():
    """Возвращает реестр в порядке показа, включая короткие расширения TAR."""
    lines = (
        Path(__file__).with_name("formats.inc").read_text(encoding="utf-8").splitlines()
    )
    return [
        Format(*next(csv.reader([s[11:-1]], skipinitialspace=True)))
        for s in lines
        if s.startswith("ZYL_FORMAT(")
    ]
