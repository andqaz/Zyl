// Общая отрисовка прогресса, статусов и кнопок отдельных операций WinUI.
#include "OperationCards.h"
#include "../../shared/formats.h"
#include "../Desktop/Process.h"
#include "../Progress/Volumes.h"
#include "Activity.h"
#include "Locale.h"
#include "OperationHistory.h"
#include "RetryPlan.h"
#include "TransferActivation.h"
#include <shlwapi.h>

namespace
{
using namespace transfer;
ui::Visibility Visible(bool show)
{
    return show ? ui::Visibility::Visible : ui::Visibility::Collapsed;
}

std::wstring Interval(uint64_t ms)
{
    if (ms < 1000)
        return std::to_wstring(ms) + L" " + Tr(L"мс");
    auto seconds = ms / 1000;
    wchar_t text[48]{};
    if (seconds >= 3600)
        swprintf_s(text, L"%llu:%02llu:%02llu", seconds / 3600, seconds / 60 % 60, seconds % 60);
    else
        swprintf_s(text, L"%02llu:%02llu", seconds / 60, seconds % 60);
    return text;
}

std::wstring Label(const Snapshot &row, const Options &options)
{
    std::wstring title = row.kind == Kind::Convert ? Tr(L"Конвертация")
                         : row.kind == Kind::Test     ? options.text(L"TestArchive")
                         : row.kind == Kind::Repair ? options.text(L"RepairZip")
                                                    : Tr(row.kind == Kind::Edit   ? L"Сохранение"
                                                         : row.kind == Kind::Pack ? L"Сжатие"
                                                                                  : L"Распаковка");
    switch (row.state)
    {
    case State::Running:
    {
        // При отсутствии имён файлов прогресс может дойти до 99 % с исходной подписью.
        const bool preparing = row.percent == 0 &&
                               (!row.file[0] || std::wstring_view(row.file) == Tr(L"Подготовка…"));
        if (row.kind == Kind::Extract)
            return Tr(preparing ? L"Подготовка к распаковке архива…" : L"Распаковка архива");
        if (row.kind == Kind::Pack)
            return Tr(preparing ? L"Подготовка к сжатию…" : L"Сжатие архива");
        return preparing ? title + L" · " + Tr(L"Подготовка…") : title;
    }
    case State::Queued:
        return title + L" · " + options.text(L"Queued");
    case State::Paused:
        return title + L" · " + options.text(L"Paused");
    case State::Waiting:
        return title + L" · " + Tr(L"Ожидает ответа");
    case State::Done:
        return title + L" · " + options.text(L"Done");
    case State::Cancelled:
        return title + L" · " + Tr(L"Отменено");
    case State::Interrupted:
        return title + L" · " + Tr(L"Прервано");
    case State::Failed:
        return title + L" · " + Tr(L"Ошибка");
    default:
        return title;
    }
}
void Hint(controls::Button const &button, const std::wstring &value)
{
    ui::Automation::AutomationProperties::SetName(button, value);
    controls::ToolTipService::SetToolTip(button, winrt::box_value(hstring(value)));
}
void Paint(controls::Grid const &card, const Snapshot &row, const Options &o, bool selected, const SYSTEMTIME &today)
{
    auto text = [&](const wchar_t *name, const std::wstring &value) {
        auto block = card.FindName(name).as<controls::TextBlock>();
        if (block.Text() != value)
            block.Text(value);
        block.Visibility(Visible(!value.empty()));
    };
    auto progress = card.FindName(L"Progress").as<controls::ProgressBar>();
    auto pause = card.FindName(L"Pause").as<controls::Button>();
    auto cancel = card.FindName(L"Cancel").as<controls::Button>();
    card.FindName(L"FocusRing").as<controls::Border>().Visibility(Visible(selected));
    auto title = card.FindName(L"Name").as<controls::TextBlock>();
    if (title.Text() != row.archive)
    {
        text(L"Name", row.archive);
        controls::ToolTipService::SetToolTip(title, winrt::box_value(title.Text()));
        auto base = volumes::Base(row.archive);
        auto format = zylFormatForPath(base.empty() ? row.archive : base.c_str());
        auto icon = o.home / L"Assets" / (std::wstring(format ? format->asset : L"Zyl") + L".png");
        wchar_t url[4096]{};
        DWORD length = ARRAYSIZE(url);
        if (SUCCEEDED(UrlCreateFromPathW(icon.c_str(), url, &length, 0)))
            card.FindName(L"Icon").as<controls::Image>().Source(ui::Media::Imaging::BitmapImage(wf::Uri(url)));
    }
    const bool active = row.Active(), paused = row.state == State::Paused;
    text(L"Action", Label(row, o));
    text(L"Timestamp", OperationTime(row.created, today));
    text(L"Percent", active && row.state != State::Queued ? std::to_wstring(row.percent) + L" %" : L"");
    progress.Visibility(Visible(active));
    progress.IsIndeterminate(row.state == State::Queued);
    progress.Value(row.percent);
    std::wstring time = std::wstring(Tr(L"Прошло")) + L" " + Interval(row.elapsed);
    if (row.state == State::Running && row.percent > 0 && row.elapsed >= 500)
        time +=
            L"\n" + std::wstring(Tr(L"Осталось")) + L" " + Interval(row.elapsed * (100 - row.percent) / row.percent);
    if (row.size)
        time += L"   ·   " + std::wstring(Tr(L"Размер")) + L" " + LocalSize(row.size);
    text(L"Timing", row.state == State::Queued ? L"" : time);
    pause.Visibility(Visible(active));
    cancel.Visibility(Visible(active));
    card.FindName(L"Dismiss").as<controls::Button>().Visibility(Visible(!active));
    if (active)
    {
        pause.IsEnabled(row.canPause && row.request == Request::None && row.state != State::Waiting);
        cancel.IsEnabled(row.request != Request::Cancel && row.state != State::Waiting);
        auto glyph = card.FindName(L"PauseIcon").as<controls::FontIcon>();
        auto next = paused ? L"\uE768" : L"\uE769";
        if (glyph.Glyph() != next || !pause.Tag())
        {
            glyph.Glyph(next);
            pause.Tag(winrt::box_value(paused));
            Hint(pause, o.text(paused ? L"Resume" : L"Pause"));
        }
    }
}

} // namespace

void transfer::OperationCards::Draw(const std::vector<Snapshot> &rows, const Options &options, bool banner)
{
    panel.FindName(L"Empty").as<controls::TextBlock>().Visibility(Visible(rows.empty()));
    panel.FindName(L"Clear").as<controls::Button>().IsEnabled(
        std::any_of(rows.begin(), rows.end(), [](auto &r) { return !r.Active(); }));
    auto children = stack.Children();
    std::map<std::wstring, controls::Grid> keep;
    SYSTEMTIME today{};
    GetLocalTime(&today);
    size_t repeatable = 0;
    for (const auto &row : rows)
    {
        std::wstring id = row.id;
        controls::Grid card{nullptr};
        if (auto it = cards.find(id); it != cards.end())
            card = it->second;
        else
        {
            card = ui::Markup::XamlReader::Load(markup).as<controls::Grid>();
            if (banner)
            {
                card.Tapped([id](auto &&, ui::Input::TappedRoutedEventArgs const &args) {
                    auto source = args.OriginalSource().try_as<ui::DependencyObject>();
                    while (source)
                    {
                        if (source.try_as<controls::Button>())
                            return;
                        source = ui::Media::VisualTreeHelper::GetParent(source);
                    }
                    LaunchCenter(id);
                });
            }
            if (retry)
            {
                auto button = card.FindName(L"Retry").as<controls::Button>();
                button.Click([id, run = retry](auto &&, auto &&) {
                    for (auto &candidate : Activities())
                        if (id == candidate.id && (candidate.state == State::Failed || candidate.state == State::Interrupted))
                        {
                            run(candidate);
                            break;
                        }
                });
            }
            auto cancel = card.FindName(L"Cancel").as<controls::Button>();
            auto dismiss = card.FindName(L"Dismiss").as<controls::Button>();
            Hint(dismiss, Tr(L"Убрать из истории"));
            dismiss.Click([id](auto &&, auto &&) { Dismiss(id); });
            Hint(cancel, Tr(L"Отменить только эту операцию"));
            cancel.Click([id](auto &&, auto &&) { Control(id, Request::Cancel); });
            card.FindName(L"Pause").as<controls::Button>().Click([id](Object const &sender, auto &&) {
                auto paused = winrt::unbox_value<bool>(sender.as<controls::Button>().Tag());
                Control(id, paused ? Request::Resume : Request::Pause);
            });
        }
        if (retry)
        {
            auto button = card.FindName(L"Retry").as<controls::Button>();
            // Не обращаемся к диску на каждом тике обновления прогресса.
            if (!button.Tag() || winrt::unbox_value<unsigned>(button.Tag()) != unsigned(row.state))
            {
                button.Tag(winrt::box_value(unsigned(row.state)));
                bool show = (row.state == State::Failed || row.state == State::Interrupted) && HasPlan(id);
                button.Visibility(Visible(show));
                if (show)
                    button.Content(winrt::box_value(hstring(Tr(L"Повторить"))));
            }
            if (button.Visibility() == ui::Visibility::Visible)
                ++repeatable;
        }
        Paint(card, row, options, focus == id, today);
        uint32_t index{}, target = uint32_t(keep.size());
        if (!children.IndexOf(card, index))
            children.InsertAt(target, card);
        else if (index != target)
        {
            children.RemoveAt(index);
            children.InsertAt(target, card);
        }
        keep.emplace(id, card);
    }
    while (children.Size() > keep.size())
        children.RemoveAtEnd();
    if (retry)
        panel.FindName(L"RetryAll").as<controls::Button>().Visibility(Visible(repeatable > 1));
    cards.swap(keep);
}
