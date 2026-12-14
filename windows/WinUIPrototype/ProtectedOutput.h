// Публикация готовых файлов через системный диалог Windows.
// Вызывается кодом упаковки и распаковки только при отказе в записи.
#pragma once
#include "../Progress/Operation.h"

namespace protected_output
{
using Moves = std::vector<std::pair<fs::path, fs::path>>;

/// Создаёт рабочую папку рядом с результатом, при отказе в доступе — в TEMP.
/// Возвращённую папку удаляет вызывающая операция. Другие ошибки передаются ей.
fs::path WorkspaceFor(const fs::path &parent, bool &fallback);

/// Передаёт оболочке только готовые результаты. Отказ отмечает событием отмены,
/// ошибки публикации передаёт вызывающему коду через исключение.
void Publish(Operation &job, const Moves &files, HWND owner = nullptr);

/// Переносит готовый файл обычным способом и обращается к оболочке при отказе.
void Move(Operation &job, const fs::path &source, const fs::path &target, bool replace, bool fallback);
} // namespace protected_output
