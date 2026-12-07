// Окно прогресса Win32 с системными контролами, темой Windows, доступным текстом и отменой через Job Object.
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
    Operation &op;
    std::thread worker;
    HFONT heading{};
    HBRUSH brush{};
    COLORREF bg{}, fg{}, accent{};
    int percent = -1;
    ULONGLONG start{};
    bool finished = false;
    bool highContrast = false;
};

static void Label(HWND w, int id, const std::wstring &text)
{
    SetDlgItemTextW(w, id, text.c_str());
}

static void Theme(HWND w, View &v)
{
    HIGHCONTRASTW hc{sizeof(hc)};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
    v.highContrast = (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    BOOL dark = v.op.options.theme == 2 || (v.op.options.theme == 0 && !light);
    DwmSetWindowAttribute(w, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    v.bg = v.highContrast ? GetSysColor(COLOR_WINDOW) : dark ? RGB(32, 32, 34) : RGB(249, 249, 250);
    v.fg = v.highContrast ? GetSysColor(COLOR_WINDOWTEXT) : dark ? RGB(245, 245, 246) : RGB(28, 28, 30);
    v.accent = SystemAccent(v.highContrast);
    if (v.brush)
        DeleteObject(v.brush);
    v.brush = CreateSolidBrush(v.bg);
    DwmSetWindowAttribute(w, DWMWA_CAPTION_COLOR, &v.bg, sizeof(v.bg));
    HWND bar = GetDlgItem(w, ID_BAR);
    SetWindowTheme(bar, L"", L"");
    SendMessageW(bar, PBM_SETBARCOLOR, 0, v.accent);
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
    auto seconds = (GetTickCount64() - v.start) * (100 - v.percent) / (1000 * v.percent);
    wchar_t duration[48], finish[64];
    swprintf_s(duration, L"%llu:%02llu", seconds / 60, seconds % 60);
    time_t end = time(nullptr) + seconds;
    tm local{};
    localtime_s(&local, &end);
    SYSTEMTIME clock{};
    clock.wHour = static_cast<WORD>(local.tm_hour);
    clock.wMinute = static_cast<WORD>(local.tm_min);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &clock, nullptr, finish, 64);
    auto text = v.op.options.text(L"RemainingTime");
    for (auto pair : {std::pair{L"{0}", duration + 0}, std::pair{L"{1}", finish + 0}})
    {
        auto pos = text.find(pair.first);
        if (pos != text.npos)
            text.replace(pos, 3, pair.second);
    }
    Label(w, ID_TIME, text);
}

static INT_PTR CALLBACK Dialog(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    auto *v = reinterpret_cast<View *>(GetWindowLongPtrW(w, DWLP_USER));
    if (msg == WM_INITDIALOG)
    {
        v = reinterpret_cast<View *>(lp);
        SetWindowLongPtrW(w, DWLP_USER, lp);
        auto &op = v->op;
        auto title = op.options.text(op.change == Operation::Change::Add      ? L"AddFiles"
                                     : op.change == Operation::Change::Delete ? L"RemoveEntries"
                                     : op.test                                ? L"TestArchive"
                                     : op.create                              ? L"NewArchive"
                                                                              : L"Extracting");
        SetWindowTextW(w, (title + L" — Zyl").c_str());
        Label(w, ID_HEADING, title);
        Label(w, ID_NAME, op.source.filename().wstring());
        Label(w, ID_TIME, op.options.text(L"Scanning"));
        Label(w, ID_PERCENT, L"…");
        Label(w, IDCANCEL, op.options.text(L"Cancel"));
        const int dpi = GetDpiForWindow(w);
        v->heading = CreateFontW(-MulDiv(15, dpi, 72), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                 CLEARTYPE_QUALITY, 0, L"Segoe UI Variable Display");
        SendDlgItemMessageW(w, ID_HEADING, WM_SETFONT, reinterpret_cast<WPARAM>(v->heading), FALSE);
        auto icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_APPICON));
        SendMessageW(w, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
        SendDlgItemMessageW(w, ID_GLYPH, STM_SETICON, reinterpret_cast<WPARAM>(icon), 0);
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
        auto d = reinterpret_cast<DRAWITEMSTRUCT *>(lp);
        if (d->CtlID != IDCANCEL)
            break;
        auto dc = d->hDC;
        int saved = SaveDC(dc);
        RECT r = d->rcItem;
        bool down = d->itemState & ODS_SELECTED;
        bool hot = d->itemState & ODS_HOTLIGHT;
        bool disabled = d->itemState & ODS_DISABLED;
        bool focus = (d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT) &&
                     !(SendMessageW(w, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
        if (v->highContrast)
        {
            DrawFrameControl(dc, &r, DFC_BUTTON,
                             DFCS_BUTTONPUSH | (down ? DFCS_PUSHED : 0) | (disabled ? DFCS_INACTIVE : 0));
        }
        else
        {
            auto brush = GetStockObject(DC_BRUSH);
            SelectObject(dc, brush);
            SelectObject(dc, GetStockObject(NULL_PEN));
            SetDCBrushColor(dc, v->bg);
            FillRect(dc, &r, (HBRUSH)brush);
            bool dark = GetRValue(v->bg) < 128;
            COLORREF fill = dark ? (down  ? RGB(67, 67, 67)
                                    : hot ? RGB(59, 59, 59)
                                          : RGB(49, 49, 49))
                                 : (down  ? RGB(216, 216, 216)
                                    : hot ? RGB(224, 224, 224)
                                          : RGB(233, 233, 233));
            SetDCBrushColor(dc, fill);
            int radius = MulDiv(8, GetDpiForWindow(w), 96);
            RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
        }
        SetTextColor(dc, disabled ? GetSysColor(COLOR_GRAYTEXT) : v->fg);
        SetBkMode(dc, TRANSPARENT);
        if (down)
            OffsetRect(&r, 0, 1);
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
            v->percent = std::max(v->percent, std::min(int(wp), 99));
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
                v->start = GetTickCount64();
                v->worker = std::thread([w, v] { Execute(w, v->op); });
                return TRUE;
            }
        }
        v->finished = true;
        KillTimer(w, 1);
        if (!v->op.error.empty())
            MessageBoxW(w, v->op.error.c_str(), v->op.options.text(L"Error").c_str(), MB_ICONERROR);
        if (v->op.verified)
        {
            SendDlgItemMessageW(w, ID_BAR, PBM_SETPOS, 100, 0);
            Label(w, ID_PERCENT, L"100 %");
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
    View view{op};
    HWND w = CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_PROGRESS), nullptr, Dialog,
                                reinterpret_cast<LPARAM>(&view));
    if (!w)
        throw std::system_error(GetLastError(), std::system_category());
    op.dialog = w;
    ShowWindow(w, SW_SHOWNORMAL);
    UpdateWindow(w);
    view.worker = std::thread([&] { Execute(w, op); });
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
        if (!IsDialogMessageW(w, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    if (view.worker.joinable())
        view.worker.join();
    op.dialog = nullptr;
    DeleteObject(view.heading);
    DeleteObject(view.brush);
    return op.error.empty() ? (op.published.empty() && !op.verified ? 2 : 0) : 1;
}
