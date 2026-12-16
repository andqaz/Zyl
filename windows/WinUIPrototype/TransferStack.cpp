// Всплывающая группа параллельных операций. Отдельный процесс WinUI читает журнал
// без запуска обозревателя архивов и не владеет рабочими процессами.
#include "TransferStack.h"
#include "../Desktop/Process.h"
#include "Locale.h"
#include "OperationCards.h"
#include "StackPlacement.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <map>
#include <shellapi.h>
#include <shlobj.h>
#include <winrt/Microsoft.UI.Composition.SystemBackdrops.h>

namespace transfer
{
namespace
{
constexpr auto readyName = L"Local\\Zyl.TransferStack.Ready";
constexpr auto instanceName = L"Local\\Zyl.TransferStack.Window";
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// Для стандартной тени оставляем рамку DWM. Размером панели управляет содержимое,
// поэтому границы не должны показывать курсор изменения размера.
LRESULT CALLBACK FixedFrame(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR)
{
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(hwnd, FixedFrame, id);
    if (msg == WM_SYSCOMMAND && (wp & 0xfff0) == SC_SIZE)
        return 0;
    auto hit = DefSubclassProc(hwnd, msg, wp, lp);
    if (msg == WM_NCHITTEST && hit >= HTLEFT && hit <= HTBOTTOMRIGHT)
        return HTBORDER;
    return hit;
}

void ApplyFrame(HWND hwnd, const controls::Grid &panel)
{
    winrt::check_bool(SetWindowSubclass(hwnd, FixedFrame, 1, 0));
    auto theme = [hwnd](ui::FrameworkElement const &root, auto &&) {
        const BOOL dark = root.ActualTheme() == ui::ElementTheme::Dark;
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    };
    panel.ActualThemeChanged(theme);
    theme(panel, nullptr);
    constexpr DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
    // Для окна без системного заголовка оставляем узкую область композиции.
    // За внешнюю тень, активность и настройки контрастности отвечает DWM.
    constexpr DWMNCRENDERINGPOLICY policy = DWMNCRP_ENABLED;
    DwmSetWindowAttribute(hwnd, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
    constexpr MARGINS frame{1, 1, 1, 1};
    DwmExtendFrameIntoClientArea(hwnd, &frame);
    constexpr COLORREF border = DWMWA_COLOR_DEFAULT;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));
}

struct Banner
{
    OperationCards view;
    ui::DispatcherTimer timer;
    winrt::handle instance, ready;
    std::map<std::wstring, Clock::time_point> expiry;
    StackPlacement placement;
    uint64_t since{};

    bool Refresh(HWND hwnd, const Options &options)
    {
        std::vector<Snapshot> rows;
        if (!ReadActivities(rows))
            return true;
        auto now = Clock::now();
        // Фильтруем только копию журнала. Окончание соседней задачи не
        // продлевает показ карточки и не удаляет её из основного центра.
        std::erase_if(expiry, [&](const auto &entry) {
            return std::none_of(rows.begin(), rows.end(), [&](const Snapshot &row) { return entry.first == row.id; });
        });
        std::erase_if(rows, [&](const Snapshot &row) {
            if (row.Active())
            {
                expiry[row.id] = Clock::time_point{};
                return false;
            }
            if (row.updated < since && !expiry.contains(row.id))
                return true;
            auto &until = expiry[row.id];
            if (until == Clock::time_point{})
                until = now + 5s;
            return now >= until;
        });
        if (rows.empty())
            return false;

        view.Draw(rows, options, true);
        placement.Layout(view.panel);
        return true;
    }
};
} // namespace

bool StackVisible()
{
    winrt::handle event(OpenEventW(SYNCHRONIZE, FALSE, readyName));
    return event && WaitForSingleObject(event.get(), 0) == WAIT_OBJECT_0;
}

bool OfferStack()
{
    if (StackVisible())
        return true;
    QUERY_USER_NOTIFICATION_STATE state{};
    if (SUCCEEDED(SHQueryUserNotificationState(&state)) &&
        (state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE || state == QUNS_NOT_PRESENT ||
         state == QUNS_QUIET_TIME))
        return false;
    // При одновременном старте только один рабочий процесс посылает запрос открытия.
    winrt::handle starting(CreateEventW(nullptr, TRUE, FALSE, L"Local\\Zyl.TransferStack.Starting"));
    if (!starting)
        return false;
    if (GetLastError() == ERROR_ALREADY_EXISTS)
        return true;
    wchar_t path[32768]{};
    if (!GetModuleFileNameW(nullptr, path, ARRAYSIZE(path)))
        return false;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    std::wstring args = L"\"" + std::wstring(path) + L"\" --zyl-transfer-stack";
    if (!CreateProcessW(path, args.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void ShowStack(ui::Window const &window, const Options &options)
{
    auto banner = std::make_shared<Banner>();
    banner->instance.attach(CreateMutexW(nullptr, FALSE, instanceName));
    if (!banner->instance || GetLastError() == ERROR_ALREADY_EXISTS)
    {
        window.Close();
        return;
    }
    // Быстрая операция может уже закончиться, пока Windows загружает WinUI.
    FILETIME created{}, exit{}, kernel{}, user{};
    winrt::check_bool(GetProcessTimes(GetCurrentProcess(), &created, &exit, &kernel, &user));
    banner->since = ((uint64_t(created.dwHighDateTime) << 32) | created.dwLowDateTime) - 10000000ULL;
    auto &view = banner->view;
    view.markup = hstring(Wide(ReadBytes(options.home / L"OperationCard.xaml")));
    view.panel = ui::Markup::XamlReader::Load(hstring(LocalMarkup(Wide(ReadBytes(options.home / L"Operations.xaml")))))
                     .as<controls::Grid>();
    view.stack = view.panel.FindName(L"Cards").as<controls::StackPanel>();
    view.panel.RequestedTheme(ui::ElementTheme(options.theme));
    view.panel.FindName(L"StackIcon").as<controls::FontIcon>().Visibility(ui::Visibility::Visible);
    const hstring title(std::wstring(Tr(L"Центр операций")) + L" — Zyl");
    view.panel.FindName(L"CenterTitle").as<controls::TextBlock>().Text(title);
    window.Title(title);
    view.panel.Padding({12, 10, 12, 12});
    view.panel.FindName(L"Clear").as<controls::Button>().Visibility(ui::Visibility::Collapsed);
    auto hide = view.panel.FindName(L"HideStack").as<controls::Button>();
    hide.Visibility(ui::Visibility::Visible);
    ui::Automation::AutomationProperties::SetName(hide, Tr(L"Скрыть панель. Операции продолжатся."));
    controls::ToolTipService::SetToolTip(hide, winrt::box_value(hstring(Tr(L"Скрыть панель. Операции продолжатся."))));
    auto weak = winrt::make_weak(window);
    hide.Click([weak](auto &&, auto &&) {
        if (auto w = weak.get())
            w.Close();
    });
    auto app = window.AppWindow();
    app.IsShownInSwitchers(false);
    auto presenter = app.Presenter().as<winrt::Microsoft::UI::Windowing::OverlappedPresenter>();
    presenter.IsAlwaysOnTop(false);
    presenter.IsMaximizable(false);
    presenter.IsMinimizable(false);
    presenter.IsResizable(true);
    // Системная рамка сохраняет тень DWM, заголовок остаётся частью разметки Zyl.
    presenter.SetBorderAndTitleBar(true, false);
    window.Content(view.panel);
    if (winrt::Microsoft::UI::Composition::SystemBackdrops::MicaController::IsSupported())
        window.SystemBackdrop(ui::Media::MicaBackdrop{});
    else
        view.panel.Background(ui::Application::Current()
                                  .Resources()
                                  .Lookup(winrt::box_value(L"ApplicationPageBackgroundThemeBrush"))
                                  .as<ui::Media::Brush>());
    HWND hwnd{};
    winrt::check_hresult(window.as<IWindowNative>()->get_WindowHandle(&hwnd));
    ApplyFrame(hwnd, view.panel);
    banner->placement.Bind(hwnd, view.panel, options.profile);
    window.Closed([banner](auto &&, auto &&) {
        banner->timer.Stop();
        banner->placement.Stop();
        banner->ready.close();
        banner->instance.close();
    });
    if (!banner->Refresh(hwnd, options))
    {
        window.Close();
        return;
    }
    banner->ready.attach(CreateEventW(nullptr, TRUE, TRUE, readyName));
    banner->timer.Interval(250ms);
    banner->timer.Tick([weak, hwnd, &options, state = std::weak_ptr<Banner>(banner)](auto &&, auto &&) {
        auto w = weak.get();
        auto b = state.lock();
        if (!w || !b)
            return;
        try
        {
            if (b->Refresh(hwnd, options))
                return;
        }
        catch (...)
        {
            OutputDebugStringW(winrt::to_message().c_str());
        }
        w.Close();
    });
    banner->timer.Start();
}
} // namespace transfer
