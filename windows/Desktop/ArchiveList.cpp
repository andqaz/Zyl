// Заголовки таблицы, выделение строк и кэш системных значков по расширению файла.
#include "ArchiveTools.h"
#include "../../shared/formats.h"
#include <shlobj.h>
#include <map>
#include <shellapi.h>
#include <shlwapi.h>

const FileVisual &FileAppearance(const Entry &e)
{
    // Кэш по расширению позволяет не обращаться к Shell для каждой видимой строки.
    // Окно и фоновая сортировка работают в разных апартаментах COM.
    static thread_local std::map<std::wstring, FileVisual> types;
    // Папки используют отдельный ключ вне пространства расширений.
    auto key = e.folder ? L"/" : fs::path(e.name).extension().wstring();
    const auto *type = e.folder ? nullptr : zylFormatForPath(e.name.c_str());
    if (type) key = L"." + std::wstring(type->ext);
    CharLowerBuffW(key.data(), (DWORD)key.size());
    // Второй результат вставки показывает, нужен ли первый запрос к Shell.
    auto [it, fresh] = types.try_emplace(key);
    if (fresh)
    {
        // Оболочка возвращает индекс в системном списке изображений и локализованное описание типа.
        SHFILEINFOW s{};
        // SHGFI_USEFILEATTRIBUTES позволяет узнать тип без извлечения файла.
        std::wstring sample = e.folder ? L"folder" : L"file" + key;
        SHGetFileInfoW(sample.c_str(), e.folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &s, sizeof(s),
                       SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_TYPENAME);
        it->second = {s.iIcon, s.szTypeName};
        if (type) {
            wchar_t exe[32768];
            DWORD length = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
            if (length && length < ARRAYSIZE(exe)) {
                int index = Shell_GetCachedImageIndexW(exe, -type->icon, 0);
                if (index >= 0) it->second.icon = index;
            }
            it->second.type = type->ext;
            CharUpperBuffW(it->second.type.data(), DWORD(it->second.type.size()));
        }
    }
    return it->second;
}

static LRESULT CALLBACK Header(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR)
{
    // Тема хранится на окне просмотрщика, выше ListView и заголовка.
    HWND w = GetParent(GetParent(h));
    if ((msg == WM_PAINT || msg == WM_PRINTCLIENT) && !GetPropW(w, L"ZylHC"))
    {
        // BeginPaint заполняет область обновления. Та же структура передаётся в EndPaint.
        PAINTSTRUCT ps{};
        // Контекст рисования может предоставить система или родитель при печати контрола.
        HDC dc = msg == WM_PAINT ? BeginPaint(h, &ps) : (HDC)wp;
        // Пока сохранён этот уровень DC, обработчик может менять шрифт, перо и цвета, не затрагивая следующую отрисовку.
        int saved = SaveDC(dc);
        // Палитра заголовка следует теме родительского окна.
        bool dark = GetPropW(w, L"ZylDark");
        // Вся клиентская ширина включает свободное место справа от столбцов.
        RECT bounds;
        GetClientRect(h, &bounds);
        // Общий объект GDI принадлежит системе. Удалять его при выходе из обработчика нельзя.
        auto brush = (HBRUSH)GetStockObject(DC_BRUSH);
        SetDCBrushColor(dc, dark ? RGB(44, 45, 47) : RGB(240, 241, 243));
        FillRect(dc, &bounds, brush);
        SetTextColor(dc, dark ? RGB(218, 219, 221) : RGB(68, 70, 74));
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0));
        // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
        int gap = MulDiv(9, GetDpiForWindow(h), 96);
        // Порядок столбцов следует текущей конфигурации таблицы.
        for (int i = 0; i < Header_GetItemCount(h); ++i)
        {
            // Границы конкретной ячейки ограничивают текст и индикатор сортировки.
            RECT r;
            Header_GetItemRect(h, i, &r);
            // Буфер получает локализованную подпись из системного заголовка.
            wchar_t label[128]{};
            // HDITEM возвращает подпись вместе с направлением сортировки.
            HDITEMW item{};
            item.mask = HDI_TEXT | HDI_FORMAT;
            item.pszText = label;
            item.cchTextMax = 128;
            Header_GetItem(h, i, &item);
            r.left += gap;
            r.right -= gap;
            if (item.fmt & (HDF_SORTUP | HDF_SORTDOWN))
            {
                // Центр стрелки учитывает сторону выравнивания числового столбца.
                int x = i == 2 ? r.left + gap : r.right - gap, y = (r.top + r.bottom) / 2;
                // Знак смещения задаёт направление стрелки сортировки.
                int dy = (item.fmt & HDF_SORTUP) ? -2 : 2;
                // Общий объект GDI принадлежит системе. Удалять его при выходе из обработчика нельзя.
                auto old = SelectObject(dc, GetStockObject(DC_PEN));
                SetDCPenColor(dc, GetTextColor(dc));
                MoveToEx(dc, x - 3, y - dy, nullptr);
                LineTo(dc, x, y + dy);
                LineTo(dc, x + 3, y - dy);
                SelectObject(dc, old);
                if (i == 2)
                    r.left += 2 * gap;
                else
                    r.right -= 2 * gap;
            }
            DrawTextW(dc, label, -1, &r, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | (i == 2 ? DT_RIGHT : DT_LEFT));
        }
        // Один пиксель отделяет шапку от содержимого.
        auto line = bounds;
        line.top = line.bottom - 1;
        SetDCBrushColor(dc, dark ? RGB(66, 67, 69) : RGB(218, 219, 221));
        FillRect(dc, &line, brush);
        RestoreDC(dc, saved);
        if (msg == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(h, Header, id);
    return DefSubclassProc(h, msg, wp, lp);
}

void InitArchiveList(HWND list)
{
    // Оболочка возвращает индекс в системном списке изображений и локализованное описание типа.
    SHFILEINFOW s{};
    // Список изображений принадлежит оболочке и может использоваться несколькими окнами.
    auto images = (HIMAGELIST)SHGetFileInfoW(L"file.txt", FILE_ATTRIBUTE_NORMAL, &s, sizeof(s),
                                             SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES);
    ListView_SetImageList(list, images, LVSIL_SMALL);
    SetWindowSubclass(ListView_GetHeader(list), Header, 1, 0);
}

bool DrawArchiveSelection(HWND w, NMLVCUSTOMDRAW &d, const Entry &e, const Options &o, size_t folderLength)
{
    // Источник уведомления WM_CUSTOMDRAW владеет строками и значками.
    auto list = d.nmcd.hdr.hwndFrom;
    // Индекс связывает запрос рисования с текущим представлением каталога.
    int index = (int)d.nmcd.dwItemSpec;
    if (GetPropW(w, L"ZylHC") || !(ListView_GetItemState(list, index, LVIS_SELECTED) & LVIS_SELECTED))
        return false;
    // ListView передаёт контекст для этой строки в уведомлении NM_CUSTOMDRAW.
    HDC dc = d.nmcd.hdc;
    // Пока сохранён этот уровень DC, обработчик может менять шрифт, перо и цвета, не затрагивая следующую отрисовку.
    int saved = SaveDC(dc);
    // Полная область строки нужна для непрерывной подсветки выбора.
    RECT row;
    ListView_GetItemRect(list, index, &row, LVIR_BOUNDS);
    // Цвет выделения берётся из системной темы.
    auto accent = (COLORREF)(ULONG_PTR)GetPropW(w, L"ZylAccent");
    SetDCBrushColor(dc, accent);
    FillRect(dc, &row, (HBRUSH)GetStockObject(DC_BRUSH));
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);
    // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
    int gap = MulDiv(8, GetDpiForWindow(list), 96);
    // Общие метаданные типа включают подпись и индекс малой иконки.
    auto &visual = FileAppearance(e);
    // Границы области значка предоставляет ListView.
    RECT icon;
    ListView_GetItemRect(list, index, &icon, LVIR_ICON);
    // Список малых значков принадлежит оболочке.
    auto images = ListView_GetImageList(list, LVSIL_SMALL);
    // Фактические размеры значка определяют его положение в строке.
    int width, height;
    ImageList_GetIconSize(images, &width, &height);
    ImageList_Draw(images, visual.icon, dc, icon.left, (row.top + row.bottom - height) / 2, ILD_TRANSPARENT);
    // Размер форматируется средствами Windows с учётом локали.
    wchar_t size[64]{};
    if (!e.folder)
        StrFormatByteSizeW(e.size, size, 64);
    // Значения перечислены в порядке столбцов таблицы.
    std::wstring values[] = {e.folder ? e.name : e.name.substr(folderLength),
                             e.folder ? o.text(L"Folder") : visual.type, size};
    // Порядок столбцов следует текущей конфигурации таблицы.
    for (int i = 0; i < 3; ++i)
    {
        // Границы конкретной ячейки ограничивают текст и индикатор сортировки.
        RECT r;
        ListView_GetSubItemRect(list, index, i, LVIR_LABEL, &r);
        r.left += i ? gap : 2;
        r.right -= gap;
        DrawTextW(dc, values[i].c_str(), -1, &r,
                  DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX | (i == 2 ? DT_RIGHT : DT_LEFT));
    }
    RestoreDC(dc, saved);
    return true;
}
