// Поток виртуального файла Проводника читает одну запись из ZIP/7z через канал ядра.
#pragma once
#include "Desktop.h"
#include <objidl.h>

/// Создаёт ленивый поток; декодирование начинается при первом чтении получателем.
HRESULT CreateEntryStream(const fs::path &core, const fs::path &archive, const Entry &entry,
                          const std::wstring &password, IStream **result, const Operation *operation = nullptr);
