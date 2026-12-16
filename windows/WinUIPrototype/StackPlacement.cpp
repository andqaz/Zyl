// Плавная привязка панели операций к углам рабочей области Windows.
// Профиль хранит номер угла, а координаты рассчитываются заново при смене DPI.
#include "StackPlacement.h"
#include "Locale.h"
#include <algorithm>
#include <cmath>
#include <dwmapi.h>
#include <winrt/Microsoft.UI.Input.h>

namespace transfer
{
namespace
{
constexpr int margin = 12;
constexpr ULONGLONG duration = 220;

RECT WorkArea(HWND window, HMONITOR target = nullptr)
{
    MONITORINFO monitor{sizeof(monitor)};
    if (!target || !GetMonitorInfoW(target, &monitor))
        winrt::check_bool(GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor));
    return monitor.rcWork;
}
void Move(HWND hwnd, POINT point)
{
    SetWindowPos(hwnd, nullptr, point.x, point.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}
} // namespace

void StackPlacement::Frame()
{
    double t = std::min(1., double(GetTickCount64() - began) / duration);
    double eased = 1 - (1 - t) * (1 - t) * (1 - t);
    Move(hwnd, {std::lround(start.x + (end.x - start.x) * eased), std::lround(start.y + (end.y - start.y) * eased)});
    if (t >= 1)
        Stop();
}

void StackPlacement::Stop()
{
    animation.Stop();
}

void StackPlacement::Snap(bool animate, HMONITOR monitor)
{
    Stop();
    auto area = WorkArea(hwnd, monitor);
    RECT bounds{};
    GetWindowRect(hwnd, &bounds);
    int pad = MulDiv(margin, GetDpiForWindow(hwnd), 96);
    // GetWindowRect включает невидимую область рамки. Отступ отсчитываем от видимого края.
    RECT visible{};
    if (!IsWindowVisible(hwnd) ||
        FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible))))
        visible = bounds;
    end = {
        corner & 1 ? area.right - pad - (visible.right - bounds.left) : area.left + pad - (visible.left - bounds.left),
        corner & 2 ? area.bottom - pad - (visible.bottom - bounds.top) : area.top + pad - (visible.top - bounds.top)};
    start = {bounds.left, bounds.top};
    if (start.x == end.x && start.y == end.y)
        return;
    BOOL allowed{};
    if (!animate || !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &allowed, 0) || !allowed)
    {
        Move(hwnd, end);
        return;
    }
    began = GetTickCount64();
    animation.Start();
}

void StackPlacement::Choose(int index, HMONITOR monitor)
{
    corner = index;
    Snap(true, monitor);
    std::error_code ec;
    fs::create_directories(settings.parent_path(), ec);
    if (ec || !WritePrivateProfileStringW(L"Zyl", L"StackCorner", std::to_wstring(corner).c_str(), settings.c_str()))
        OutputDebugStringW(L"Zyl: cannot save notification corner");
}

void StackPlacement::Bind(HWND window, const controls::Grid &panel, const fs::path &profile)
{
    hwnd = window;
    settings = profile / L"winui.ini";
    corner = GetPrivateProfileIntW(L"Zyl", L"StackCorner", 1, settings.c_str()) & 3;
    animation.Interval(std::chrono::milliseconds(16));
    animation.Tick([this](auto &&, auto &&) { Frame(); });
    auto handle = panel.FindName(L"DragArea").as<controls::Grid>();
    controls::ToolTipService::SetToolTip(handle, winrt::box_value(hstring(Tr(L"Перетащите панель к нужному углу экрана"))));
    handle.PointerPressed([this](Object const &sender, ui::Input::PointerRoutedEventArgs const &args) {
        auto grid = sender.as<controls::Grid>();
        if (dragging || !GetCursorPos(&pressed) || !args.GetCurrentPoint(grid).Properties().IsLeftButtonPressed() ||
            !grid.CapturePointer(args.Pointer()))
            return;
        dragging = true;
        args.Handled(true);
    });
    // Жест выбирает угол. До отпускания указателя панель не следует за мышью.
    handle.PointerReleased([this](Object const &sender, ui::Input::PointerRoutedEventArgs const &args) {
        if (!dragging)
            return;
        dragging = false;
        sender.as<controls::Grid>().ReleasePointerCapture(args.Pointer());
        POINT cursor{};
        if (!GetCursorPos(&cursor) ||
            (std::abs(cursor.x - pressed.x) < GetSystemMetrics(SM_CXDRAG) &&
             std::abs(cursor.y - pressed.y) < GetSystemMetrics(SM_CYDRAG)))
            return;
        auto monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
        auto area = WorkArea(hwnd, monitor);
        Choose((cursor.x * 2 >= area.left + area.right ? 1 : 0) |
               (cursor.y * 2 >= area.top + area.bottom ? 2 : 0), monitor);
    });
    handle.PointerCaptureLost([this](auto &&, auto &&) { dragging = false; });
    auto menu = controls::MenuFlyout();
    const wchar_t *labels[] = {L"Слева вверху", L"Справа вверху", L"Слева внизу", L"Справа внизу"};
    for (int i = 0; i < 4; ++i)
    {
        controls::MenuFlyoutItem option;
        option.Text(Tr(labels[i]));
        option.Click([this, i](auto &&, auto &&) { Choose(i); });
        menu.Items().Append(option);
    }
    auto button = panel.FindName(L"Position").as<controls::Button>();
    button.Visibility(ui::Visibility::Visible);
    button.Flyout(menu);
    ui::Automation::AutomationProperties::SetName(button, Tr(L"Выбрать угол экрана для панели"));
    controls::ToolTipService::SetToolTip(button, winrt::box_value(hstring(Tr(L"Выбрать угол экрана для панели"))));
}

void StackPlacement::Layout(const controls::Grid &panel)
{
    if (dragging || animation.IsEnabled())
        return;
    auto area = WorkArea(hwnd);
    auto scale = GetDpiForWindow(hwnd) / 96.f;
    auto maxHeight = std::min(640.f, (area.bottom - area.top) / scale - 2 * margin);
    auto width = std::min(410.f, (area.right - area.left) / scale - 2 * margin);
    panel.Width(width);
    panel.FindName(L"CardScroll").as<controls::ScrollViewer>().MaxHeight(std::max(60.f, maxHeight - 72.f));
    panel.Measure({width, maxHeight});
    int h = int(std::ceil(panel.DesiredSize().Height * scale));
    int w = int(std::ceil(width * scale));
    RECT bounds{};
    GetWindowRect(hwnd, &bounds);
    // Размер XAML относится к клиентской области. Толщину рамки задаёт Windows.
    RECT client{};
    GetClientRect(hwnd, &client);
    if (IsWindowVisible(hwnd) && client.right == w && client.bottom == h)
    {
        Snap(false);
        return;
    }
    bool first = !IsWindowVisible(hwnd);
    w += bounds.right - bounds.left - client.right;
    h += bounds.bottom - bounds.top - client.bottom;
    SetWindowPos(hwnd, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
    Snap(false);
    if (first)
    {
        Move(hwnd, {end.x, end.y + (corner & 2 ? 1 : -1) * int(24 * scale)});
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        Snap(true);
    }
}
} // namespace transfer
