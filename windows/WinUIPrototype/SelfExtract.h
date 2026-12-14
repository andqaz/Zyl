// Нативный модуль SFXWin для команд черновика и открытого архива.
#pragma once
#include "../Desktop/Desktop.h"

/// Переносит содержимое архива в SFX через временную папку того же тома.
void ConvertArchive(HWND owner, Operation &op);

/// Упаковывает источники задания и публикует проверенный EXE с учётом отмены.
void PackSelfExtracting(HWND owner, Operation &op);
