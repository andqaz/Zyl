// Окно прогресса Win32 с системными контролами, темой Windows, доступным текстом и отменой через Job Object.
#include "ButtonSize.h"
#include "../../shared/formats.h"
#include "Operation.h"
#include "ExtractMerge.h"
#include "resource.h"
#include "SystemAccent.h"
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <algorithm>
#include <thread>
#include <time.h>

struct View
{
    // Владелец окна держит задание живым до выхода из модального цикла.
    Operation &op;
    // Длительная операция не должна блокировать сообщения рисования и отмены.
    std::thread worker;
    bool sevenZip = false;
    // Заголовку нужен собственный шрифт на текущем DPI.
    HFONT heading{};
    // Кисть фона используется при обработке WM_CTLCOLOR.
    HBRUSH brush{};
    // Фон, текст и акцент составляют один набор для текущей темы.
    COLORREF bg{}, fg{}, accent{};
    // До первого сообщения декодера достоверной оценки прогресса нет.
    int percent = -1;
    // Отсчёт времени по монотонному GetTickCount64 для оценки оставшейся длительности.
    ULONGLONG start{};
    // Отличает обычное закрытие от запроса отмены работающего задания.
    bool finished = false;
    // В режиме высокой контрастности используем системные цвета доступности.
    bool highContrast = false;
};

static void Label(HWND w, int id, const std::wstring &text)
{
    SetDlgItemTextW(w, id, text.c_str());
}

static void Theme(HWND w, View &v)
{
    // При высокой контрастности приоритет имеют системные цвета.
    HIGHCONTRASTW hc{sizeof(hc)};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
    v.highContrast = (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    // Параметр Windows содержит DWORD и его размер в байтах.
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    // Ветка оформления учитывает выбранную тему или текущую яркость фона.
    BOOL dark = v.op.options.theme == 2 || (v.op.options.theme == 0 && !light);
    DwmSetWindowAttribute(w, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    v.bg = v.highContrast ? GetSysColor(COLOR_WINDOW) : dark ? RGB(32, 32, 34) : RGB(249, 249, 250);
    v.fg = v.highContrast ? GetSysColor(COLOR_WINDOWTEXT) : dark ? RGB(245, 245, 246) : RGB(28, 28, 30);
    v.accent = SystemAccent(v.highContrast);
    if (v.brush)
        DeleteObject(v.brush);
    v.brush = CreateSolidBrush(v.bg);
    DwmSetWindowAttribute(w, DWMWA_CAPTION_COLOR, &v.bg, sizeof(v.bg));
    // Нативный progress bar получает значения реального прогресса.
    HWND bar = GetDlgItem(w, ID_BAR);
    SetWindowTheme(bar, L"", L"");
    SendMessageW(bar, PBM_SETBARCOLOR, 0, v.highContrast ? v.accent :
        v.sevenZip ? (dark ? RGB(187,154,235) : RGB(112,75,185))
                   : (dark ? RGB(114,182,237) : RGB(33,118,190)));
    SendMessageW(bar, PBM_SETBKCOLOR, 0,
                 v.highContrast ? GetSysColor(COLOR_WINDOW)
                 : dark         ? RGB(66, 68, 70)
                                : RGB(221, 225, 226));
    RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

static void Estimate(HWND w, View &v)
{
    if (v.percent <= 0)
        return;
    // Монотонный счётчик подходит для интервалов независимо от перевода системных часов.
    auto seconds = (GetTickCount64() - v.start) * (100 - v.percent) / (1000 * v.percent);
    // Длительность и локальное время завершения форматируются отдельно.
    wchar_t duration[48], finish[64];
    swprintf_s(duration, L"%llu:%02llu", seconds / 60, seconds % 60);
    // Ожидаемый момент окончания выражен в календарном времени.
    time_t end = time(nullptr) + seconds;
    // Переход к локальному часовому поясу нужен только для показа.
    tm local{};
    localtime_s(&local, &end);
    // Windows форматирует значение по настройкам пользователя.
    SYSTEMTIME clock{};
    clock.wHour = static_cast<WORD>(local.tm_hour);
    clock.wMinute = static_cast<WORD>(local.tm_min);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &clock, nullptr, finish, 64);
    // Порядок времени и длительности задаётся переводом.
    auto text = v.op.options.text(L"RemainingTime");
    for (auto pair : {std::pair{L"{0}", duration + 0}, std::pair{L"{1}", finish + 0}})
    {
        // Место подстановки определяется строкой ресурса.
        auto pos = text.find(pair.first);
        if (pos != text.npos)
            text.replace(pos, 3, pair.second);
    }
    Label(w, ID_TIME, text);
}

static INT_PTR CALLBACK Dialog(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    // Диалог заимствует состояние у вызывающего кода на время обработки сообщений.
    auto *v = reinterpret_cast<View *>(GetWindowLongPtrW(w, DWLP_USER));
    if (msg == WM_INITDIALOG)
    {
        v = reinterpret_cast<View *>(lp);
        SetWindowLongPtrW(w, DWLP_USER, lp);
        // Окно отображает состояние одного фонового задания.
        auto &op = v->op;
        // Заголовок выбирается по действию, которое можно отменить.
        auto title = op.options.text(op.change == Operation::Change::Batch ? L"SavingChanges"
                                     : op.change == Operation::Change::Add      ? L"AddFiles"
                                     : op.change == Operation::Change::Delete ? L"RemoveEntries"
                                     : op.test                                ? L"TestArchive"
                                     : op.create                              ? L"NewArchive"
                                                                              : L"Extracting");
        SetWindowTextW(w, (title + L" — Zyl").c_str());
        Label(w, ID_HEADING, title);
        const auto archive = op.create ? op.output : op.source;
        v->sevenZip = archive.empty() ? op.options.format == 1 : _wcsicmp(archive.extension().c_str(), L".7z") == 0;
        auto displayName = archive.filename().wstring();
        if (archive.empty()) {
            std::error_code ec;
            displayName = (fs::is_directory(op.source, ec) ? op.source.filename() : op.source.stem()).wstring();
            displayName += L"." + std::wstring(zylDefaultFormat(op.options.format)->ext);
        }
        Label(w, ID_NAME, displayName);
        Label(w, ID_TIME, op.options.text(L"Scanning"));
        Label(w, ID_PERCENT, L"…");
        Label(w, IDCANCEL, op.options.text(L"Cancel"));
        LayoutDialogButtons(w, {IDCANCEL});
        // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
        const int dpi = GetDpiForWindow(w);
        v->heading = CreateFontW(-MulDiv(15, dpi, 72), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                 CLEARTYPE_QUALITY, 0, L"Segoe UI Variable Display");
        SendDlgItemMessageW(w, ID_HEADING, WM_SETFONT, reinterpret_cast<WPARAM>(v->heading), FALSE);
        // Малый значок заголовка берётся из ресурсов приложения.
        auto icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_APPICON));
        SendMessageW(w, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
        const auto *type = zylFormatForPath(displayName.c_str());
        auto formatIcon = LoadImageW(GetModuleHandleW(nullptr),
            MAKEINTRESOURCEW(type ? type->icon : ID_APPICON), IMAGE_ICON,
            MulDiv(64,dpi,96), MulDiv(64,dpi,96), LR_SHARED);
        SendDlgItemMessageW(w, ID_GLYPH, STM_SETICON, reinterpret_cast<WPARAM>(formatIcon), 0);
        SendDlgItemMessageW(w, ID_BAR, PBM_SETRANGE32, 0, 100);
        Theme(w, *v);
        SendMessageW(w, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
        v->start = GetTickCount64();
        SetTimer(w, 1, 1000, nullptr);
        return TRUE;
    }
    if (!v)
        return FALSE;
    switch (msg)
    {
    case WM_DWMCOLORIZATIONCOLORCHANGED:
    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE:
        Theme(w, *v);
        return TRUE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)wp, v->fg);
        SetBkColor((HDC)wp, v->bg);
        return reinterpret_cast<INT_PTR>(v->brush);
    case WM_DRAWITEM: {
        // Windows предоставляет размеры и состояние кнопки для WM_DRAWITEM.
        auto d = reinterpret_cast<DRAWITEMSTRUCT *>(lp);
        if (d->CtlID != IDCANCEL)
            break;
        // За пределами этого сообщения контекст использовать нельзя.
        auto dc = d->hDC;
        // Пока сохранён этот уровень DC, обработчик может менять шрифт, перо и цвета, не затрагивая следующую отрисовку.
        int saved = SaveDC(dc);
        // Клиентские границы кнопки ограничивают заливку и клавиатурный фокус.
        RECT r = d->rcItem;
        // Нажатие меняет тон заливки до отправки команды.
        bool down = d->itemState & ODS_SELECTED;
        // Наведение отличается от активного нажатия.
        bool hot = d->itemState & ODS_HOTLIGHT;
        // Временно недоступная отмена получает системный вид.
        bool disabled = d->itemState & ODS_DISABLED;
        // Контур выводится только при видимом клавиатурном фокусе.
        bool focus = (d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT) &&
                     !(SendMessageW(w, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
        if (v->highContrast)
        {
            DrawFrameControl(dc, &r, DFC_BUTTON,
                             DFCS_BUTTONPUSH | (down ? DFCS_PUSHED : 0) | (disabled ? DFCS_INACTIVE : 0));
        }
        else
        {
            // Общий объект GDI принадлежит системе. Удалять его при выходе из обработчика нельзя.
            auto brush = GetStockObject(DC_BRUSH);
            SelectObject(dc, brush);
            SelectObject(dc, GetStockObject(NULL_PEN));
            SetDCBrushColor(dc, v->bg);
            FillRect(dc, &r, (HBRUSH)brush);
            // Ветка оформления учитывает выбранную тему или текущую яркость фона.
            bool dark = GetRValue(v->bg) < 128;
            // Оттенок зависит от темы и состояния кнопки.
            COLORREF fill = dark ? (down  ? RGB(67, 67, 67)
                                    : hot ? RGB(59, 59, 59)
                                          : RGB(49, 49, 49))
                                 : (down  ? RGB(216, 216, 216)
                                    : hot ? RGB(224, 224, 224)
                                          : RGB(233, 233, 233));
            SetDCBrushColor(dc, fill);
            // Масштаб берём у конкретного окна: соседний монитор может иметь другой DPI.
            int radius = MulDiv(8, GetDpiForWindow(w), 96);
            RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
        }
        SetTextColor(dc, disabled ? GetSysColor(COLOR_GRAYTEXT) : v->fg);
        SetBkMode(dc, TRANSPARENT);
        if (down)
            OffsetRect(&r, 0, 1);
        // Команда отмены переводится языком данного задания.
        auto label = v->op.options.text(L"Cancel");
        DrawTextW(dc, label.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (focus)
        {
            InflateRect(&r, -4, -4);
            DrawFocusRect(dc, &r);
        }
        RestoreDC(dc, saved);
        return TRUE;
    }
    case WM_TIMER:
        if (IsWindowEnabled(GetDlgItem(w, IDCANCEL)))
            Estimate(w, *v);
        return TRUE;
    case WM_ZYL_CONFLICT:
        ShowConflictDialog(w, v->op, *reinterpret_cast<ConflictPrompt *>(lp));
        return TRUE;
    case WM_ZYL_PROGRESS:
        if (WaitForSingleObject(v->op.cancel.value, 0) != WAIT_OBJECT_0)
        {
            const int next = std::clamp(int(wp), 0, 99);
            if (next <= v->percent) return TRUE;
            v->percent = next;
            SendDlgItemMessageW(w, ID_BAR, PBM_SETPOS, v->percent, 0);
            Label(w, ID_PERCENT, std::to_wstring(v->percent) + L" %");
            Estimate(w, *v);
        }
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) != IDCANCEL)
            break;
        [[fallthrough]];
    case WM_CLOSE:
        if (!v->finished)
        {
            SetEvent(v->op.cancel.value);
            TerminateJobObject(v->op.job.value, ERROR_CANCELLED);
            EnableWindow(GetDlgItem(w, IDCANCEL), FALSE);
            Label(w, ID_TIME, v->op.options.text(L"Cancelling"));
        }
        return TRUE;
    case WM_ZYL_FINISH:
        v->worker.join();
        if (v->op.needsPassword && WaitForSingleObject(v->op.cancel.value, 0) == WAIT_TIMEOUT)
        {
            v->op.needsPassword = false;
            if (RequestPassword(w, v->op))
            {
                v->percent = -1;
                SendDlgItemMessageW(w, ID_BAR, PBM_SETPOS, 0, 0);
                Label(w, ID_PERCENT, L"…");
                Label(w, ID_TIME, v->op.options.text(L"Scanning"));
                v->start = GetTickCount64();
                v->worker = std::thread([w, v] { Execute(w, v->op); });
                return TRUE;
            }
        }
        v->finished = true;
        KillTimer(w, 1);
        if (!v->op.error.empty())
            MessageBoxW(w, v->op.error.c_str(), v->op.options.text(L"Error").c_str(), MB_ICONERROR);
        if ((v->op.verified || !v->op.published.empty()) && v->op.error.empty() &&
            WaitForSingleObject(v->op.cancel.value, 0) == WAIT_TIMEOUT)
        {
            v->percent = 100;
            SendDlgItemMessageW(w, ID_BAR, PBM_SETPOS, 100, 0);
            Label(w, ID_PERCENT, L"100 %");
            RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        }
        if (v->op.verified)
        {
            Label(w, ID_TIME, v->op.options.text(L"TestPassed"));
            MessageBoxW(w, (v->op.source.filename().wstring() + L"\n" + v->op.options.text(L"TestPassed")).c_str(),
                        v->op.options.text(L"TestArchive").c_str(), MB_ICONINFORMATION);
        }
        DestroyWindow(w);
        return TRUE;
    case WM_DESTROY:
        PostQuitMessage(0);
        return TRUE;
    }
    return FALSE;
}

int ShowProgress(Operation &op)
{
    // Представление и рабочий поток живут до окончания диалога.
    View view{op};
    // Немодальное окно прогресса обслуживает собственный цикл сообщений.
    HWND w = CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_PROGRESS), nullptr, Dialog,
                                reinterpret_cast<LPARAM>(&view));
    if (!w)
        throw std::system_error(GetLastError(), std::system_category());
    op.dialog = w;
    ShowWindow(w, SW_SHOWNORMAL);
    UpdateWindow(w);
    view.worker = std::thread([&] { Execute(w, op); });
    // Цикл передаёт клавиатурную навигацию менеджеру диалогов.
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
        if (!IsDialogMessageW(w, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    if (view.worker.joinable()) {
        // При выходе из цикла до WM_ZYL_FINISH больше некому обслуживать запросы работника.
        SetEvent(op.cancel.value);
        TerminateJobObject(op.job.value, ERROR_CANCELLED);
        if (IsWindow(w)) DestroyWindow(w);
        view.worker.join();
    }
    op.dialog = nullptr;
    DeleteObject(view.heading);
    DeleteObject(view.brush);
    return op.error.empty() ? (op.published.empty() && !op.verified ? 2 : 0) : 1;
}
