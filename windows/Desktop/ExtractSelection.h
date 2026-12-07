// Связывает выделение в виртуальной папке архива с отменяемой операцией распаковки.
#pragma once
#include "Desktop.h"
#include <memory>

/// Создаёт план для выбранных записей и потомков папок. Пути вывода отсчитываются от открытой папки архива.
/// Ошибки путей и конфликтующие записи сообщаются до записи пользовательских файлов.
std::shared_ptr<Operation> PlanSelection(const Options &options, const Session &session,
                                         const std::vector<Entry> &catalog, const std::wstring &folder,
                                         const std::vector<std::wstring> &selected, const fs::path &destination);
