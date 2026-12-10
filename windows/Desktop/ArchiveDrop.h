// Подключает OLE-перетаскивание файлов Проводника и групповой диалог выбора.
#pragma once
#include "Desktop.h"
#include <functional>
using DropFolder = std::function<bool(POINTL, bool, bool)>;
using DropPaths = std::function<void(std::vector<std::wstring>)>;

/// Регистрирует принимающее окно с эффектом копирования и подсветкой папки назначения.
void RegisterArchiveDrop(HWND window, DropFolder hover, DropPaths accept);

/// Проверяет тип сброшенного объекта без открытия архива.
bool IsDroppedArchive(const std::wstring &name);

/// Возвращает полные пути всех файлов CF_HDROP, сохраняя имена Unicode.
std::vector<std::wstring> ReadDrop(HDROP drop);

/// Возвращает выделенные пути. Подпись включает подтверждение папок и смешанного выбора.
std::vector<std::wstring> PickInputs(HWND owner, const wchar_t *selectionLabel = nullptr);
