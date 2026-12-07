// Общий контракт публикации распакованных файлов для Проводника и просмотрщика.
#pragma once
#include "Operation.h"

struct ConflictPrompt
{
    const fs::path &destination;
    bool canReplace;
    ConflictAction choice = ConflictAction::Ask;
    bool applyAll = false;
};

/// Объединяет каталоги, разрешает конфликты и публикует проверенные записи на томе назначения.
/// При contents=true переносит содержимое source непосредственно в destination. Ошибки возвращаются исключением.
void PublishExtracted(HWND owner, Operation &op, const fs::path &source, const fs::path &destination, bool contents);

/// Получает решение для одного конфликта в модальном окне владельца.
void ShowConflictDialog(HWND owner, Operation &op, ConflictPrompt &prompt);
