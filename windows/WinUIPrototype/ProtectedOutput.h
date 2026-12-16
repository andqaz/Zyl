// Публикация готовых файлов через системный диалог Windows.
// Вызывается кодом упаковки и распаковки только при отказе в записи.
#pragma once
#include "../Progress/Operation.h"

namespace protected_output
{
using Moves = std::vector<std::pair<fs::path, fs::path>>;

// Максимальная длина общей таблицы путей, в символах UTF-16.
inline constexpr size_t MaxPlanChars = 32 * 1024 * 1024;

/// Запрашивает UAC только для переноса результатов MSIX. Ожидает завершения помощника.
void PublishPackage(Operation &job, const Moves &files, HWND owner);

/// Создаёт рабочую папку рядом с результатом, при отказе в доступе — в TEMP.
/// Возвращённую папку удаляет вызывающая операция. Другие ошибки передаются ей.
fs::path WorkspaceFor(const fs::path &parent, bool &fallback);

/// Предлагает выбрать доступную папку без повышения прав. Вызывать только в STA.
/// Возвращает фактическое назначение, при отмене бросает hresult_canceled.
fs::path SaveElsewhere(Operation &job, const Moves &files, const fs::path &requested, HWND owner, bool contents);

/// Публикует готовые результаты и возвращает их фактический путь.
/// Для contents назначение обозначает каталог с выбранными записями.
/// Отказ отмечает событием отмены, ошибки передаёт через исключение.
fs::path Publish(Operation &job, const Moves &files, const fs::path &requested, HWND owner = nullptr,
                 bool contents = false);

/// Переносит готовый файл обычным способом и обращается к оболочке при отказе.
fs::path Move(Operation &job, const fs::path &source, const fs::path &target, bool replace, bool fallback);
} // namespace protected_output
