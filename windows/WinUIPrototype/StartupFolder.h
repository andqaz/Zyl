// Выбор начальной папки главного окна WinUI и привязка к общим настройкам Zyl.
#pragma once
#include "WinUI.h"

/// Возвращает сохранённую папку или системные «Документы», если выбор недоступен.
fs::path StartupFolder(const fs::path &profile);

/// Заполняет список библиотек и подключает выбор произвольной папки через диалог Windows.
void BindStartupFolder(const controls::NavigationView &panel, HWND owner, const fs::path &profile);
