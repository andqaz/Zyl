// Представление команд просмотра и системных значков записей ZIP и 7z.
#pragma once
#include "Desktop.h"
#include <commctrl.h>
struct FileVisual
{
    // Индекс малой иконки в системном списке изображений.
    int icon;
    // Локализованное имя типа файла от оболочки.
    std::wstring type;
};
/// Получает системную миниатюру типа файла без доступа к файлам архива.
const FileVisual &FileAppearance(const Entry &entry);

/// Присоединяет системную коллекцию иконок и оформляет заголовок списка.
void InitArchiveList(HWND list);

/// Рисует выбранную строку списка, сохраняя системную высококонтрастную тему.
bool DrawArchiveSelection(HWND window, NMLVCUSTOMDRAW &draw, const Entry &entry, const Options &options, size_t folderLength);

/// Отрисовывает кнопку панели команд с глифом Fluent и доступной системной подписью.
bool DrawArchiveTool(HWND window, NMCUSTOMDRAW &draw);

/// Открывает меню для строки или свободной области списка в экранных координатах.
void ShowArchiveMenu(HWND window, POINT at, const Options &options, const class ArchiveRows &rows, bool allowExternal);

/// Рисует рамку поиска или переключатель кодировки в палитре просмотрщика.
void DrawViewerField(HWND window, const DRAWITEMSTRUCT &item);

/// Подключает оформление к стандартной строке состояния Win32.
void InitArchiveStatus(HWND status);

/// Открывает меню команд, для которых не хватило ширины окна.
void ShowMoreTools(HWND window);

/// Располагает команды, строку пути, таблицу и сведения о текущей папке.
void LayoutArchive(HWND window);

/// Возвращает общий глиф команды для панели и меню просмотрщика.
wchar_t ArchiveGlyph(UINT id);
