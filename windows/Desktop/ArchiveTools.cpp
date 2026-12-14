// Компактная панель команд на нативных кнопках с подписями, состояниями фокуса и иконками Windows.
#include "ArchiveTools.h"
#include "PopupTheme.h"
// Порядок команд определяет и панель, и выпадающее меню переполнения.
static constexpr struct
{
    // Идентификатор связан с обработчиком WM_COMMAND.
    int id;
    // Кодовая точка в системном шрифте значков.
    wchar_t glyph;
} commands[] = {{ID_OPEN, 0xe838}, {ID_PACK, 0xe710}, {ID_ADD, 0xe8b7},  {ID_DELETE, 0xe74d},     {ID_EXTRACT, 0xe896},
                {ID_TEST, 0xe73e}, {ID_FILE, 0xe890}, {ID_SAVE, 0xe74e}, {ID_SFX, 0xe756}, {ID_PROPERTIES, 0xe90f}, {ID_PREF, 0xe713}, {ID_HELP, 0xe897}, {ID_ABOUT, 0xe946}};

static int SeparatorBefore(int id)
{
    switch (id) {
    case ID_EXTRACT: return ID_SEP1;
    case ID_SAVE: return ID_SEP2;
    case ID_PROPERTIES: return ID_SEP3;
    case ID_HELP: return ID_SEP4;
    default: return 0;
    }
}

wchar_t ArchiveGlyph(UINT id)
{
    if (id == ID_EXTRACT_SELECTED) id = ID_EXTRACT;
    if (id == ID_SFX) return 0xe756;
    if (id == ID_MORE) return 0xe712;
    if (id == ID_SELECT_ALL) return 0xe8b3;
    for (auto cmd : commands)
        if (cmd.id == id) return cmd.glyph;
    return 0;
}

void LayoutArchive(HWND w)
{
    // Доступная область ограничивает размещение и рисование элементов.
    RECT r;
    GetClientRect(w, &r);
    // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
    int dpi = GetDpiForWindow(w);
    // Размеры макета заданы при 96 DPI и переводятся в пиксели здесь.
    auto px = [&](int n) { return MulDiv(n, dpi, 96); };
    // Дочерние окна получают новые границы без копирования старых пикселей.
    // Весь кадр инвалидируем после пересчёта колонок, включая рамку поля поиска.
    auto move = [&](int id, int x, int y, int width, int height) {
        SetWindowPos(GetDlgItem(w, id), nullptr, x, y, width, height,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOCOPYBITS);
    };
    // Доступная ширина учитывает поля панели с обеих сторон.
    int margin = px(8), width = r.right - 2 * margin;
    // Число команд должно совпадать с длиной таблицы значков.
    constexpr int count = sizeof(commands) / sizeof(commands[0]);
    // Снимок оформления даёт подписи для текущего языка.
    auto options = static_cast<Options *>(GetPropW(w, L"ZylToolOptions"));
    if (!options)
        return;
    // Подписи измеряются шрифтом окна, чтобы все три языка помещались и при увеличенном DPI.
    int sizes[count]{}, total = 0;
    // Контекст, полученный у окна, нужно вернуть через ReleaseDC.
    HDC dc = GetDC(w);
    // Прежний объект понадобится восстановить, прежде чем освободить заменивший его ресурс.
    auto labelFont = (HFONT)GetPropW(w, L"ZylToolLabel");
    if (!labelFont || (INT_PTR)GetPropW(w, L"ZylLabelDpi") != dpi) {
        auto replacement = CreateFontW(-MulDiv(8, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                                       0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        for (auto command : commands)
            SendDlgItemMessageW(w, command.id, WM_SETFONT, (WPARAM)replacement, FALSE);
        DeleteObject(labelFont);
        labelFont = replacement;
        SetPropW(w, L"ZylToolLabel", labelFont);
        SetPropW(w, L"ZylLabelDpi", (HANDLE)(INT_PTR)dpi);
    }
    auto old = SelectObject(dc, labelFont);
    // Индекс связывает команду с измеренной шириной кнопки.
    for (int i = 0; i < count; ++i)
    {
        // Идентификатор связан с обработчиком WM_COMMAND.
        auto id = commands[i].id;
        // Краткие переводы команд измеряем до решения, какие кнопки поместятся на панели.
        auto label = id == ID_ADD      ? options->text(L"ToolAdd")
                     : id == ID_DELETE ? options->text(L"ToolDelete")
                                       : WindowText(GetDlgItem(w, id));
        // Измеренная ширина учитывает перевод и фактический шрифт.
        SIZE extent{};
        GetTextExtentPoint32W(dc, label.c_str(), (int)label.size(), &extent);
        sizes[i] = std::max(px(45), int(extent.cx) + px(10)) + (SeparatorBefore(id) ? px(9) : 0);
        total += sizes[i];
    }
    SelectObject(dc, old);
    ReleaseDC(w, dc);
    // Сначала убираем свободные поля у самых широких подписей. Так последние группы
    // остаются видимыми и в узком окне, а короткие подписи сохраняют свою ширину.
    while (total > width) {
        auto widest = std::max_element(sizes, sizes + count);
        if (*widest <= px(34)) break;
        --*widest;
        --total;
    }
    const int moreWidth = px(40);
    int shown = count;
    if (total > width)
        while (shown && total + moreWidth > width)
            total -= sizes[--shown];
    // Левая граница следующей видимой кнопки.
    int x = margin;
    // Индекс связывает команду с измеренной шириной кнопки.
    for (int i = 0; i < count; ++i)
    {
        int gap = 0;
        if (auto separator = SeparatorBefore(commands[i].id)) {
            ShowWindow(GetDlgItem(w, separator), i < shown ? SW_SHOWNA : SW_HIDE);
            if (i < shown) {
                move(separator, x + px(4), px(12), std::max(1, px(2)), px(38));
                gap = px(9);
            }
        }
        ShowWindow(GetDlgItem(w, commands[i].id), i < shown ? SW_SHOWNA : SW_HIDE);
        if (i < shown)
        {
            move(commands[i].id, x + gap, px(5), sizes[i] - gap, px(53));
            x += sizes[i];
        }
    }
    SetDlgItemTextW(w, ID_MORE, options->text(L"MoreTools").c_str());
    ShowWindow(GetDlgItem(w, ID_MORE), shown < count ? SW_SHOWNA : SW_HIDE);
    move(ID_MORE, x, px(5), moreWidth, px(53));
    move(ID_UP, margin, px(65), px(31), px(27));
    const int encodingWidth = (GetWindowLongPtrW(GetDlgItem(w, ID_ENCODING), GWL_STYLE) & WS_VISIBLE) ? std::min(px(214), int(r.right / 2)) : 0;
    move(ID_PATH, margin + px(40), px(69), std::max(0, width - px(505)), px(22));
    move(ID_BATCH, r.right - margin - px(460), px(65), px(140), px(27));
    move(ID_SEARCH_ALL, r.right - margin - px(315), px(65), px(109), px(27));
    int searchLeft = r.right - margin - px(205);
    move(ID_SEARCH_FRAME, searchLeft, px(65), px(205), px(27));
    HDC searchDC = GetDC(w);
    auto previousFont = SelectObject(searchDC, (HFONT)SendDlgItemMessageW(w, ID_SEARCH, WM_GETFONT, 0, 0));
    TEXTMETRICW metrics{};
    GetTextMetricsW(searchDC, &metrics);
    SelectObject(searchDC, previousFont);
    ReleaseDC(w, searchDC);
    int textHeight = std::min(int(metrics.tmHeight), px(27));
    move(ID_SEARCH, searchLeft + px(9), px(65) + (px(27) - textHeight) / 2,
         px(205) - 2 * px(9), textHeight);
    // Эта координата разделяет таблицу и строку состояния.
    int statusTop = r.bottom - px(28);
    const int listTop = px(100);
    move(ID_LIST, 0, listTop, r.right, std::max(0, statusTop - listTop));
    int statusWidth = r.right - encodingWidth;
    move(ID_STATUS, 0, statusTop, statusWidth, px(28));
    if (encodingWidth) move(ID_ENCODING, statusWidth, statusTop, encodingWidth, px(28));
    // Последняя секция занимает остаток клиентской ширины.
    int parts[] = {statusWidth / 3, 2 * statusWidth / 3, -1};
    SendDlgItemMessageW(w, ID_STATUS, SB_SETPARTS, 3, (LPARAM)parts);
    // Колонки переразмещаются после изменения размера таблицы.
    auto list = GetDlgItem(w, ID_LIST);
    // Клиентская область таблицы учитывает её полосу прокрутки.
    RECT content{};
    GetClientRect(list, &content);
    ListView_SetColumnWidth(list, 0, std::max(1L, content.right - px(270)));
    ListView_SetColumnWidth(list, 1, px(172));
    ListView_SetColumnWidth(list, 2, px(98));
    RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

void ShowMoreTools(HWND w)
{
    // Вызывающая сторона владеет меню вплоть до завершения выбора команды.
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return;
    bool previous = false;
    for (auto command : commands)
    {
        // В меню нужны команды, кнопки которых скрыты из-за нехватки места.
        HWND button = GetDlgItem(w, command.id);
        if (!IsWindowVisible(button)) {
            if (previous && SeparatorBefore(command.id)) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            previous = true;
            AppendMenuW(menu, MF_STRING | (IsWindowEnabled(button) ? MF_ENABLED : MF_GRAYED), command.id,
                        WindowText(button).c_str());
        }
    }
    // Экранные координаты задают точку открытия всплывающего меню.
    RECT rect{};
    GetWindowRect(GetDlgItem(w, ID_MORE), &rect);
    // Идентификатор возвращается в общий обработчик команд.
    auto selected = TrackArchivePopup(w, menu, {rect.left, rect.bottom});
    DestroyMenu(menu);
    if (selected)
        PostMessageW(w, WM_COMMAND, selected, 0);
}

bool DrawArchiveTool(HWND w, NMCUSTOMDRAW &d)
{
    if (!GetPropW(w, L"ZylArchive") || GetPropW(w, L"ZylHC") || d.dwDrawStage != CDDS_PREPAINT)
        return false;
    // Кодовая точка в системном шрифте значков.
    wchar_t glyph = ArchiveGlyph((UINT)d.hdr.idFrom);
    if (!glyph)
        return false;
    // Тема и признаки наведения, нажатия и доступности вместе определяют палитру.
    bool dark = GetPropW(w, L"ZylDark"), hot = d.uItemState & CDIS_HOT, down = d.uItemState & CDIS_SELECTED,
         disabled = !IsWindowEnabled(d.hdr.hwndFrom);
    // Контекст предоставлен системой на время пользовательской отрисовки.
    HDC dc = d.hdc;
    // Пока сохранён этот уровень DC, обработчик может менять шрифт, перо и цвета, не затрагивая следующую отрисовку.
    int saved = SaveDC(dc);
    // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
    int dpi = GetDpiForWindow(w);
    // Размеры макета заданы при 96 DPI и переводятся в пиксели здесь.
    auto px = [&](int n) { return MulDiv(n, dpi, 96); };
    // Цвет Win32 хранится в формате COLORREF, который ожидают функции GDI.
    COLORREF bg = dark ? RGB(32, 33, 35) : RGB(249, 249, 249), fg = dark ? RGB(245, 245, 245) : RGB(33, 33, 33);
    // Доступная область ограничивает размещение и рисование элементов.
    RECT r = d.rc;
    SetDCBrushColor(dc, bg);
    // Общий объект GDI принадлежит системе. Удалять его при выходе из обработчика нельзя.
    auto brush = GetStockObject(DC_BRUSH);
    FillRect(dc, &r, (HBRUSH)brush);
    SelectObject(dc, brush);
    SelectObject(dc, GetStockObject(NULL_PEN));
    if ((hot || down) && !disabled)
    {
        SetDCBrushColor(dc, dark ? RGB(57, 58, 60) : RGB(231, 232, 234));
        RoundRect(dc, r.left, r.top, r.right, r.bottom, px(8), px(8));
    }
    SetBkMode(dc, TRANSPARENT);
    // Общий шрифт значков хранится в свойствах окна.
    auto font = (HFONT)GetPropW(w, L"ZylToolFont");
    if (!font)
    {
        font = CreateFontW(-px(21), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                           L"Segoe Fluent Icons");
        SetPropW(w, L"ZylToolFont", font);
    }
    // Прежний объект понадобится восстановить, прежде чем освободить заменивший его ресурс.
    auto old = SelectObject(dc, font);
    SetTextColor(dc, disabled ? GetSysColor(COLOR_GRAYTEXT) : fg);
    // Верхняя часть кнопки отведена под значок.
    RECT icon = r;
    icon.top += px(3);
    icon.bottom = icon.top + px(28);
    DrawTextW(dc, &glyph, 1, &icon, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, GetPropW(w, L"ZylToolLabel"));
    // Область подписи отделена от области значка.
    RECT label = r;
    label.top += px(31);
    label.bottom -= px(3);
    // Текст кнопки учитывает локализованную короткую подпись.
    auto text = WindowText(d.hdr.hwndFrom);
    if (d.hdr.idFrom == ID_ADD || d.hdr.idFrom == ID_DELETE)
    {
        // Переводы доступны через свойства окна просмотрщика.
        if (auto o = (Options *)GetPropW(w, L"ZylToolOptions"))
            text = o->text(d.hdr.idFrom == ID_ADD ? L"ToolAdd" : L"ToolDelete");
    }
    DrawTextW(dc, text.c_str(), -1, &label, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if ((d.uItemState & CDIS_FOCUS) && !(SendMessageW(w, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
    {
        InflateRect(&r, -2, -2);
        DrawFocusRect(dc, &r);
    }
    RestoreDC(dc, saved);
    return true;
}
