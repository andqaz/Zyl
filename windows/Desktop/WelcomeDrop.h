// Определяет области сброса стартового окна, подсвечивает цель и выбирает имя нового архива.
#pragma once
#include "Desktop.h"

enum class DropZone { Hidden, Extract, Pack };

/// Выбирает действие в клиентских координатах. Деление окна нужно только для набора архивов.
DropZone HitDropZone(int x, int width, bool archives);

/// Обновляет положение слоя поверх стартовой страницы и возвращает цель в экранной точке.
DropZone UpdateDropZones(HWND owner, POINTL screen, bool active, bool archives, DropZone previous);

/// Рисует тематические зоны в координатах дочернего контрола, используя язык окна.
void PaintDropZones(HWND owner, const DRAWITEMSTRUCT &item, const Options &options, DropZone zone, bool archives);

/// Возвращает путь архива рядом с выбранными элементами, учитывая формат настроек.
fs::path DropArchiveName(const std::vector<std::wstring> &paths, const Options &options);
