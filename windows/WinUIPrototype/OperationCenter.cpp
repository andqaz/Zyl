// Центр операций главного окна. Загружает карточки WinUI по запросу,
// сохраняет фокус кнопок при обновлении и передаёт команды владельцу задания.
#include "../Desktop/Process.h"
#include "Locale.h"
#include "OperationCards.h"
#include "Shell.h"
#include "RetryPlan.h"

namespace
{
using namespace transfer;
ui::Visibility Visible(bool show)
{
    return show ? ui::Visibility::Visible : ui::Visibility::Collapsed;
}

struct Center : OperationCards
{
    controls::Flyout flyout;
    std::vector<Snapshot> pending;
    std::vector<Snapshot> displayed;

    void Refresh(const Options &options)
    {
        if (ReadActivities(displayed))
            Draw(displayed, options);
    }
};
} // namespace

void Shell::BindCenter(std::wstring focus, bool restoreInterrupted)
{
    auto anchor = item<controls::Button>(L"Operations");
    auto count = item<controls::TextBlock>(L"OperationCount");
    auto center = std::make_shared<Center>();
    auto retry = [this, weak = std::weak_ptr<Center>(center)](std::vector<Snapshot> rows) {
        if (auto state = weak.lock())
        {
            state->pending = std::move(rows);
            state->flyout.Hide();
        }
    };
    // Сначала отпускаем захват ввода Flyout. Вложенный цикл ContentDialog
    // нельзя запускать синхронно из обработчика кнопки внутри открытой панели.
    center->flyout.Closed([this, weak = std::weak_ptr<Center>(center)](auto &&, auto &&) {
        auto state = weak.lock();
        if (!state || state->pending.empty())
            return;
        root.DispatcherQueue().TryEnqueue([this, weak, rows = std::exchange(state->pending, {})] {
            if (weak.lock())
                Guard([&] { RetryOperations(rows); });
        });
    });
    center->retry = [retry](const Snapshot &row) { retry({row}); };
    SetPropW(hwnd, L"ZylCenter", HANDLE(1));
    CenterRequest(hwnd);
    center->focus = std::move(focus);
    centerTimer = ui::DispatcherTimer();
    centerTimer.Interval(std::chrono::milliseconds(250));
    // Обработчик кнопки не должен удерживать собственное окно через цепочку ссылок.
    auto open = [this, weakAnchor = winrt::make_weak(anchor), center, retry] {
        auto anchor = weakAnchor.get();
        if (!anchor || !anchor.XamlRoot())
            return;
        if (!center->panel)
        {
            center->markup = hstring(Wide(ReadBytes(options.home / L"OperationCard.xaml")));
            center->panel =
                ui::Markup::XamlReader::Load(hstring(LocalMarkup(Wide(ReadBytes(options.home / L"Operations.xaml")))))
                    .as<controls::Grid>();
            center->stack = center->panel.FindName(L"Cards").as<controls::StackPanel>();
            center->flyout.Content(center->panel);
            center->flyout.Placement(controls::Primitives::FlyoutPlacementMode::BottomEdgeAlignedRight);
            center->panel.FindName(L"RetryAll").as<controls::Button>().Click([retry](auto &&, auto &&) {
                auto rows = Activities();
                std::erase_if(rows, [](const Snapshot &row) {
                    return (row.state != State::Failed && row.state != State::Interrupted) || !HasPlan(row.id);
                });
                std::reverse(rows.begin(), rows.end());
                retry(std::move(rows));
            });
            center->panel.FindName(L"Clear").as<controls::Button>().Click(
                [this, weak = std::weak_ptr<Center>(center)](auto &&, auto &&) {
                    if (auto state = weak.lock())
                    {
                        ClearFinished(state->displayed);
                        state->Refresh(options);
                    }
                });
        }
        center->Refresh(options);
        if (!center->flyout.IsOpen())
            center->flyout.ShowAt(anchor);
        if (auto it = center->cards.find(center->focus); it != center->cards.end())
        {
            root.DispatcherQueue().TryEnqueue([card = it->second] { card.StartBringIntoView(); });
        }
    };
    anchor.Click([open, center](auto &&, auto &&) {
        center->focus.clear();
        open();
    });
    centerTimer.Tick([this, count, center, open](auto &&, auto &&) {
        auto requested = CenterRequest(hwnd);
        if (!requested.empty())
        {
            center->focus = requested;
            if (inSettings)
                LeavePreferences();
            open();
        }
        auto &rows = center->displayed;
        if (!ReadActivities(rows))
            return;
        auto active = std::count_if(rows.begin(), rows.end(), [](auto &row) { return row.Active(); });
        count.Visibility(Visible(active > 0));
        if (active)
            count.Text(std::to_wstring(active));
        if (center->flyout.IsOpen())
            center->Draw(rows, options);
    });
    root.Loaded([this, center, open, restoreInterrupted](auto &&, auto &&) {
        centerTimer.Start();
        // Показываем прерванную очередь без автоматического выполнения действий.
        if (restoreInterrupted && center->focus.empty())
            for (auto &row : Activities())
                if (row.state == State::Interrupted && HasPlan(row.id))
                {
                    center->focus = row.id;
                    break;
                }
        if (!center->focus.empty())
            root.DispatcherQueue().TryEnqueue(open);
    });
    window.Closed([this, center](auto &&, auto &&) {
        centerTimer.Stop();
        RemovePropW(hwnd, L"ZylCenter");
        CenterRequest(hwnd, true);
        if (center->flyout.IsOpen())
            center->flyout.Hide();
    });
}
