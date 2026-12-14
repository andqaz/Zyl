// Общий выбор кодовой страницы для строки состояния ZIP и предпросмотра.
#pragma once
#include "WinUI.h"

/// Создаёт стандартный ComboBox с автоматическим режимом и ручными вариантами.
/// В режиме текста дополнительно доступны UTF-16 и расширенные таблицы.
controls::ComboBox EncodingPicker(const Options &options, bool text, const std::wstring &automatic, unsigned current,
                                  std::function<void(unsigned)> changed);
/// Возвращает краткое название кодовой страницы для подписи автоматического режима.
std::wstring PageName(unsigned page);
