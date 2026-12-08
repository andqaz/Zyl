// Управление очередью одного окна: согласование повторных действий и подтверждение сброса.
#pragma once
#include "Desktop.h"

/// Добавляет намерение пользователя. Повторная команда для того же имени заменяет предыдущую.
void QueueChange(std::vector<PendingChange> &, PendingChange, const Options &);

/// Показывает исходные файлы и целевые имена перед применением очереди.
void ReviewChanges(HWND, const std::vector<PendingChange> &, const Options &);

/// Запрашивает разрешение на выход из режима с непустой очередью.
bool DiscardChanges(HWND, const std::vector<PendingChange> &, const Options &);
