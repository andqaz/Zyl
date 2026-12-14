// Режим поиска в адресной строке. Сохраняет введённый фильтр при работе
// со списком и возвращает навигацию при закрытии или уходе из пустого поля.
#include "Shell.h"

namespace
{
bool Inside(ui::DependencyObject node, const ui::DependencyObject &parent)
{
    while (node)
    {
        if (node == parent)
            return true;
        node = ui::Media::VisualTreeHelper::GetParent(node);
    }
    return false;
}
} // namespace

void Shell::OpenSearch()
{
    item<controls::TextBox>(L"Location").Visibility(ui::Visibility::Collapsed);
    item<controls::Grid>(L"SearchHost").Visibility(ui::Visibility::Visible);
    search.Focus(ui::FocusState::Programmatic);
}

void Shell::CloseSearch()
{
    auto host = item<controls::Grid>(L"SearchHost");
    if (host.Visibility() == ui::Visibility::Collapsed)
        return;
    host.Visibility(ui::Visibility::Collapsed);
    if (!search.Text().empty())
        search.Text(L"");
}

void Shell::BindSearch()
{
    using Key = winrt::Windows::System::VirtualKey;
    // Под полупрозрачным полем ввода не должны оставаться путь и кнопка поиска.
    auto location = item<controls::TextBox>(L"Location");
    auto host = item<controls::Grid>(L"SearchHost");
    auto updateAddress = [this](auto &&, auto &&) {
        const bool editing = item<controls::TextBox>(L"Location").Visibility() == ui::Visibility::Visible;
        const bool searching = item<controls::Grid>(L"SearchHost").Visibility() == ui::Visibility::Visible;
        item<controls::Border>(L"Address")
            .Visibility(editing || searching ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    };
    location.RegisterPropertyChangedCallback(ui::UIElement::VisibilityProperty(), updateAddress);
    host.RegisterPropertyChangedCallback(ui::UIElement::VisibilityProperty(), updateAddress);
    item<controls::Button>(L"OpenSearch").Click([this](auto &&, auto &&) { OpenSearch(); });
    item<controls::Button>(L"ReturnPath").Click([this](auto &&, auto &&) {
        CloseSearch();
        item<controls::Button>(L"OpenSearch").Focus(ui::FocusState::Programmatic);
    });
    item<controls::Border>(L"Address").Tapped([this](auto &&, ui::Input::TappedRoutedEventArgs const &e) {
        auto node = e.OriginalSource().try_as<ui::DependencyObject>();
        while (node)
        {
            if (node.try_as<controls::Button>() || node.try_as<controls::BreadcrumbBarItem>())
                return;
            node = ui::Media::VisualTreeHelper::GetParent(node);
        }
        EditLocation();
    });
    root.PreviewKeyDown([this](auto &&, ui::Input::KeyRoutedEventArgs const &e) {
        if (popup || packing || inSettings || loading)
            return;
        if (e.Key() == Key::F && (GetKeyState(VK_CONTROL) & 0x8000))
        {
            e.Handled(true);
            OpenSearch();
        }
        else if (e.Key() == Key::Escape && item<controls::Grid>(L"SearchHost").Visibility() == ui::Visibility::Visible)
        {
            e.Handled(true);
            CloseSearch();
            list.Focus(ui::FocusState::Programmatic);
        }
    });
    search.TextChanged([this](auto &&, auto &&) { Refresh(); });
    search.QuerySubmitted([this](auto &&, auto &&) { Refresh(); });
    host.GotFocus(
        [this](auto &&, auto &&) { item<controls::Border>(L"SearchRing").Visibility(ui::Visibility::Visible); });
    host.LostFocus([this](auto &&, auto &&) {
        auto focused = ui::Input::FocusManager::GetFocusedElement(root.XamlRoot()).try_as<ui::DependencyObject>();
        if (Inside(focused, item<controls::Grid>(L"SearchHost")))
            return;
        item<controls::Border>(L"SearchRing").Visibility(ui::Visibility::Collapsed);
        if (search.Text().empty())
            CloseSearch();
    });
}
