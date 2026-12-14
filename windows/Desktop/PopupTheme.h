// Общий контракт оформления всплывающих меню просмотрщика и панели инструментов.
#pragma once
#include <windows.h>

/// Показывает готовое HMENU в экранных координатах и возвращает выбранную команду или ноль.
UINT TrackArchivePopup(HWND owner, HMENU menu, POINT position, UINT alignment = TPM_LEFTALIGN | TPM_TOPALIGN, bool rounded = false);

/// Измеряет или рисует строку меню. Возвращает TRUE для обработанного сообщения владельца.
bool PaintArchivePopup(HWND owner, UINT message, LPARAM data);
