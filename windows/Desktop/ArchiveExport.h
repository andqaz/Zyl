// Публикует выбранные элементы архива как виртуальные файлы OLE.
#pragma once
#include "Desktop.h"
#include <shobjidl.h>

/// Создаёт объект Shell с дескрипторами выбранных файлов и отложенной выдачей их содержимого.
HRESULT CreateArchiveExport(const Options &options, const Session &session, const std::vector<Entry> &entries,
                            const std::wstring &folder, const std::vector<std::wstring> &selected,
                            IDataObject **result);
