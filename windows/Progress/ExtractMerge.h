// Общий контракт публикации распакованных файлов для Проводника и просмотрщика.
#pragma once
#include "Operation.h"

struct ConflictPrompt
{
    // Конфликтующий путь показывается пользователю до записи.
    const fs::path &destination;
    // Папку и специальные объекты нельзя перезаписывать как обычный файл.
    bool canReplace;
    // Ask также обозначает закрытие запроса без выбора.
    ConflictAction choice = ConflictAction::Ask;
    // Меняет решение только до окончания текущей распаковки.
    bool applyAll = false;
};

/// Объединяет каталоги, разрешает конфликты и публикует проверенные записи на томе назначения.
/// При contents=true переносит содержимое source непосредственно в destination. Ошибки возвращаются исключением.
void PublishExtracted(HWND owner, Operation &op, const fs::path &source, const fs::path &destination, bool contents, bool fallback = false);

/// Получает решение для одного конфликта в модальном окне владельца.
void ShowConflictDialog(HWND owner, Operation &op, ConflictPrompt &prompt);
