// Раскладка главного окна WinUI. Разделители меняют ширину панелей в единицах XAML.
// В профиль записываются только размеры, выбранные пользователем при перетаскивании.
#include "Locale.h"
#include "Shell.h"
#include <algorithm>
#include <cmath>
#include <winrt/Microsoft.UI.Input.h>

namespace
{
constexpr double MinPlaces = 180, MinDetails = 284, Gap = 4, OuterMargin = 8;
constexpr double DetailsThreshold = 1188;
constexpr double MinBrowser = 552;
constexpr double CompactBrowser = 368;

double LeftLimit(double width, double right)
{
    const double reserved = right ? MinBrowser + right + Gap : CompactBrowser;
    return std::max(MinPlaces, width - 2 * OuterMargin - Gap - reserved);
}

double RightLimit(double width, double left)
{
    return std::max(MinDetails, width - 2 * OuterMargin - 2 * Gap - left - MinBrowser);
}

ui::Visibility Show(bool value)
{
    return value ? ui::Visibility::Visible : ui::Visibility::Collapsed;
}
} // namespace

void Shell::BindDividers()
{
    namespace input = winrt::Microsoft::UI::Input;
    // В узком окне освобождаем место для имени только у видимых строк.
    item<controls::Grid>(L"Browser").SizeChanged([this](auto &&, const ui::SizeChangedEventArgs &e) {
        bool compact = e.NewSize().Width < MinBrowser;
        if (compact == compactRows)
            return;
        compactRows = compact;
        auto header = item<controls::Grid>(L"FileHeader");
        header.ColumnDefinitions().GetAt(1).Width({compact ? 8.0 : 152.0, ui::GridUnitType::Pixel});
        header.Children().GetAt(1).Visibility(Show(!compact));
        if (auto panel = list.ItemsPanelRoot())
            for (auto child : panel.Children())
                if (auto item = child.try_as<controls::ListViewItem>())
                    if (auto row = item.ContentTemplateRoot().try_as<controls::Grid>())
                        LayoutDate(row);
    });
    const auto file = options.profile / L"winui.ini";
    const auto bind = [this, &file](const wchar_t *id, const wchar_t *key, bool left, ui::FrameworkElement panel) {
        auto divider = item<controls::Border>(id);
        divider.as<ui::IUIElementProtected>().ProtectedCursor(
            input::InputSystemCursor::Create(input::InputSystemCursorShape::SizeWestEast));
        auto &preferred = left ? placesWidth : detailsWidth;
        preferred = GetPrivateProfileIntW(L"Zyl", key, static_cast<int>(panel.Width()), file.c_str());
        divider.PointerPressed([this, panel](const Object &sender, const ui::Input::PointerRoutedEventArgs &e) {
            auto handle = sender.as<controls::Border>();
            auto point = e.GetCurrentPoint(root);
            if (!handle.Tag() && point.Properties().IsLeftButtonPressed() && handle.CapturePointer(e.Pointer()))
            {
                handle.Tag(winrt::box_value(wf::Point{point.Position().X, static_cast<float>(panel.Width())}));
                e.Handled(true);
            }
        });
        divider.PointerMoved([this, left](const Object &sender, const ui::Input::PointerRoutedEventArgs &e) {
            auto handle = sender.as<controls::Border>();
            if (!handle.Tag() || !handle.PointerCaptures().Size() ||
                handle.PointerCaptures().GetAt(0).PointerId() != e.Pointer().PointerId())
                return;
            const auto start = winrt::unbox_value<wf::Point>(handle.Tag());
            const double delta = std::round(e.GetCurrentPoint(root).Position().X - start.X);
            if (left)
            {
                auto details = item<controls::Grid>(L"Inspector");
                const double right = details.Visibility() == ui::Visibility::Visible ? details.Width() : 0;
                placesWidth = std::clamp(start.Y + delta, MinPlaces, LeftLimit(root.ActualWidth(), right));
            }
            else
                detailsWidth = std::clamp(start.Y - delta, MinDetails,
                                          RightLimit(root.ActualWidth(), item<controls::Border>(L"Places").Width()));
            Panels();
            e.Handled(true);
        });
        divider.PointerReleased([](const Object &sender, const ui::Input::PointerRoutedEventArgs &e) {
            sender.as<controls::Border>().ReleasePointerCapture(e.Pointer());
        });
        divider.PointerCaptureLost([this, file, key, panel](const Object &sender, auto &&) {
            auto handle = sender.as<controls::Border>();
            if (!handle.Tag())
                return;
            const auto start = winrt::unbox_value<wf::Point>(handle.Tag());
            handle.Tag(nullptr);
            if (start.Y == panel.Width())
                return;
            std::error_code ec;
            fs::create_directories(file.parent_path(), ec);
            if (ec || !WritePrivateProfileStringW(L"Zyl", key, std::to_wstring(std::lround(panel.Width())).c_str(),
                                                  file.c_str()))
                Dialog(Tr(L"Ошибка"), Tr(L"Не удалось сохранить настройки"));
        });
    };
    bind(L"LeftDivider", L"PlacesWidth", true, item<controls::Border>(L"Places"));
    bind(L"RightDivider", L"DetailsWidth", false, item<controls::Grid>(L"Inspector"));
}

void Shell::LayoutDate(const controls::Grid &row) const
{
    row.ColumnDefinitions().GetAt(2).Width({compactRows ? 0.0 : 144.0, ui::GridUnitType::Pixel});
    row.Children().GetAt(2).Visibility(Show(!compactRows));
}

void Shell::Panels()
{
    UpdateHistory();
    const bool active = bool(visible);
    item<controls::Grid>(L"Commands").Visibility(Show(active));
    item<controls::Grid>(L"Navigation").Visibility(Show(active && !inSettings));
    auto places = item<controls::Border>(L"Places");
    auto details = item<controls::Grid>(L"Inspector");
    const auto width = root.ActualWidth();
    const bool right = active && !composer && infoVisible && width >= DetailsThreshold;
    const double rightWidth = std::clamp(detailsWidth, MinDetails, RightLimit(width, MinPlaces));
    const double left = std::clamp(placesWidth, MinPlaces, LeftLimit(width, right ? rightWidth : 0));
    places.Width(left);
    details.Width(std::clamp(detailsWidth, MinDetails, RightLimit(width, left)));
    item<controls::Border>(L"RightDivider").Visibility(Show(right));
    const double w = width - left - Gap;
    auto box = item<controls::Border>(L"Composer");
    bool narrow = w < 995;
    controls::Grid::SetColumn(box, narrow ? 0 : 1);
    controls::Grid::SetColumnSpan(box, narrow ? 2 : 1);
    box.HorizontalAlignment(ui::HorizontalAlignment::Right);
    auto browser = item<controls::Grid>(L"Browser");
    controls::Grid::SetColumnSpan(browser, right || composer ? 1 : 2);
    browser.Visibility(Show(active && !(composer && narrow)));
    item<controls::Button>(L"BrowseFolder").Visibility(Show(Disk()));
    for (auto id : {L"Add", L"Remove"})
        item<controls::Button>(id).Visibility(Show(!Disk()));
    list.CanDragItems(!Disk());
    if (!right && details.Visibility() == ui::Visibility::Visible)
    {
        // Скрытая панель не должна удерживать декодированный файл и исходный текст.
        auto badge = item<controls::Image>(L"Badge");
        badge.Tag(nullptr);
        badge.Source(nullptr);
        item<controls::TextBox>(L"PreviewText").Text(L"");
        item<controls::Border>(L"TextEncoding").Child(nullptr);
    }
    details.Visibility(Show(right));
    item<controls::AppBarToggleButton>(L"Pane").IsChecked(right);
    item<controls::AppBarToggleButton>(L"Pane").IsEnabled(active && !composer && width >= DetailsThreshold);
    for (auto name : {L"Reload"})
        item<controls::Button>(name).IsEnabled(active && !loading);
    item<controls::Button>(L"Up").IsEnabled(active && !loading);
}
