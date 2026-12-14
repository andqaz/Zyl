// Связывает выделение в виртуальной папке архива с отменяемой операцией распаковки.
#pragma once
#include "Desktop.h"
#include <memory>

/// Создаёт план для выбранных записей и потомков папок. Пути вывода отсчитываются от открытой папки архива.
/// Ошибки путей и конфликтующие записи сообщаются до записи пользовательских файлов.
std::shared_ptr<Operation> PlanSelection(const Options &options, const Session &session,
                                         const std::vector<Entry> &catalog, const std::wstring &folder,
                                         const std::vector<std::wstring> &selected, const fs::path &destination);

#ifdef ZYL_WINUI
/// В рабочем потоке заново проверяет выделение из плана и извлекает его с прогрессом в window.
/// При изменении архива или неполном наборе записей выбрасывает исключение до записи файлов.
void RetrySelection(HWND window, Operation &op);
#endif
