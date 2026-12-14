// Быстрый просмотр стандартных ZIP в WinUI. Общий каталог ядра остаётся
// источником данных для ZIP64, дополнительных полей и старых кодировок.
#pragma once
#include "../Desktop/Desktop.h"
#include <optional>

/// Возвращает полный каталог с меткой кодировки или nullopt для перехода к ядру.
/// Отмена через stop возвращает пустой список без запуска дочернего процесса.
std::optional<std::vector<Entry>> SmallZipCatalog(const fs::path &path, std::wstring *label, std::stop_token stop);
