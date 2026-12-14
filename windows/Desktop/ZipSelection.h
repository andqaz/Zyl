// Общий проверенный план вывода для потокового и пакетного декодеров.
// Путь относительно рабочей папки вычисляется только в ExtractSelection.
#pragma once
#include "Desktop.h"

struct SelectionItem
{
    // Метаданные и полное имя, по которому декодер находит запись.
    Entry entry;
    // Путь в назначении отсчитывается от открытой в просмотрщике папки.
    fs::path relative;
};

#ifdef ZYL_WINUI
/// Читает небольшую выборку из заблокированного ZIP через комплектную 7z.dll.
/// Возвращает false до начала записи, если нужен обычный потоковый декодер.
/// После начала записи любая ошибка прерывает операцию. progress принимает число записанных байтов.
bool TryZipSelection(HANDLE snapshot, Operation &op, const fs::path &stage,
                     const std::vector<const SelectionItem *> &files, const std::function<void(uint64_t)> &progress);
#endif
