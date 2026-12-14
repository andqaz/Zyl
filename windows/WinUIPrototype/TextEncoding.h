// Декодирование ограниченного буфера предпросмотра независимо от имён в ZIP.
// Использует системную ICU для старых кодировок и строгую проверку Unicode.
#pragma once
#include <string>
#include <string_view>

/// Возвращает кодовую страницу текста. Для двоичных данных бросает исключение.
unsigned DetectTextPage(std::string_view bytes);
/// Декодирует текст без BOM. Ошибочные последовательности и NUL запрещены.
std::wstring DecodeText(std::string_view bytes, unsigned page);
