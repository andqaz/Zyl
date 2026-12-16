"""Разбирает маски и числовые фильтры каталога Zyl до обхода строк, без зависимости от GTK."""

import datetime
import fnmatch
import math
import operator
import re

_COMPARE = {
    "<": operator.lt,
    "<=": operator.le,
    "=": operator.eq,
    ">=": operator.ge,
    ">": operator.gt,
}
_SIZE = re.compile(r"(\d+(?:\.\d+)?)([kmg]i?b|b)?")
_LIMIT = re.compile(r"(size|date):(<=|>=|<|>|=)?(.+)")


def bound(key, value):
    """Преобразует границу в байты или дату YYYYMMDD. Ошибочный фильтр остаётся частью имени."""
    if key == "date":
        if not re.fullmatch(r"\d{4}-\d{2}-\d{2}", value):
            raise ValueError(value)
        datetime.date.fromisoformat(value)
        return int(value.replace("-", ""))
    m = _SIZE.fullmatch(value)
    if not m:
        raise ValueError(value)
    number, unit = m.groups()
    size = float(number) * 1024 ** "bkmg".index((unit or "b")[0])
    if not math.isfinite(size):
        raise ValueError(value)
    return size


class Query:
    """Условия поиска, общие для архива и обычной папки."""

    def __init__(self, text):
        words = []
        self.limits = []
        for token in text.casefold().split():
            match = _LIMIT.fullmatch(token)
            if match:
                key, op, raw = match.groups()
                try:
                    limit = bound(key, raw)
                except ValueError:
                    words.append(token)
                else:
                    self.limits.append((key, _COMPARE[op or "="], limit))
            else:
                words.append(token)
        self.text = " ".join(words)
        self.mask = (
            re.compile(fnmatch.translate(self.text))
            if "*" in self.text or "?" in self.text
            else None
        )

    def matches(self, name, size, day, folder):
        """Исключает папки из поиска по размеру, а записи без даты из поиска по дате."""
        for key, compare, limit in self.limits:
            if key == "size":
                if folder or not compare(size, limit):
                    return False
            elif not day or not compare(day, limit):
                return False
        if not self.text:
            return True
        if self.mask:
            return bool(self.mask.match(name.casefold()))
        return self.text in name.casefold()
