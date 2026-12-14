// Навигация по файловой системе для WinUI. Боковая панель и выбор диска
// используют один список мест и общую проверку несохранённых правок.
#include "Locale.h"
#include "Places.h"
#include "Shell.h"
#include <algorithm>

void Shell::GoTo(const fs::path &path)
{
    if (packing || loading || reading || busy || inSettings || popup)
        return;
    Guard([&] {
        std::error_code ec;
        if (fs::is_regular_file(path, ec))
            OpenNew(path);
        else if (Disk() || CanLeave())
            Browse(path);
    });
    HighlightPlace();
}

void Shell::HighlightPlace()
{
    auto current = directory.wstring();
    if (current.back() != L'\\')
        current += L'\\';
    size_t best = 0;
    controls::ListView selected{nullptr};
    int index = -1;
    for (auto id : {L"LibraryList", L"CloudList", L"DriveList"})
    {
        auto group = item<controls::ListView>(id);
        group.SelectedIndex(-1);
        int i = 0;
        for (auto object : group.Items())
        {
            auto path = std::wstring(winrt::unbox_value<hstring>(object.as<controls::Grid>().Tag()));
            if (path.back() != L'\\')
                path += L'\\';
            if (path.size() > best && !_wcsnicmp(current.c_str(), path.c_str(), path.size()))
            {
                selected = group;
                index = i;
                best = path.size();
            }
            ++i;
        }
    }
    if (selected)
        selected.SelectedIndex(index);
}

void Shell::LoadPlaces()
{
    auto places = ReadPlaces();
    auto fill = [this](const wchar_t *id, const std::vector<Place> &items) {
        auto group = item<controls::ListView>(id);
        group.Items().Clear();
        for (auto &place : items)
        {
            controls::Grid row;
            row.Tag(winrt::box_value(hstring(place.path.wstring())));
            controls::ToolTipService::SetToolTip(row, row.Tag());
            controls::Image icon;
            icon.Width(20);
            icon.Height(20);
            icon.HorizontalAlignment(ui::HorizontalAlignment::Left);
            PlaceIcon(icon, place.path);
            controls::TextBlock label;
            label.Margin({32, 0, 0, 0});
            label.Text(place.name);
            label.TextTrimming(ui::TextTrimming::CharacterEllipsis);
            label.VerticalAlignment(ui::VerticalAlignment::Center);
            row.Children().Append(icon);
            row.Children().Append(label);
            ui::Automation::AutomationProperties::SetName(row, place.name);
            group.Items().Append(row);
        }
    };
    controls::MenuFlyout menu;
    for (auto &place : places.drives)
    {
        controls::MenuFlyoutItem drive;
        drive.Text(place.name);
        drive.Click([this, path = place.path](auto &&, auto &&) { GoTo(path); });
        menu.Items().Append(drive);
    }
    item<controls::Button>(L"Drives").Flyout(menu);
    // Облачный том остаётся доступен по букве в адресной строке.
    std::erase_if(places.drives, [&](const Place &drive) {
        return std::any_of(places.clouds.begin(), places.clouds.end(),
                           [&](const Place &cloud) { return drive.path == cloud.path; });
    });
    fill(L"LibraryList", places.library);
    fill(L"DriveList", places.drives);
    fill(L"CloudList", places.clouds);
    item<controls::TextBlock>(L"CloudTitle")
        .Visibility(places.clouds.empty() ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    HighlightPlace();
}

void Shell::EditLocation()
{
    CloseSearch();
    auto box = item<controls::TextBox>(L"Location");
    box.Text((Disk() ? directory : parents.empty() ? archive : parents.front()).wstring());
    box.Visibility(ui::Visibility::Visible);
    box.Focus(ui::FocusState::Programmatic);
    box.SelectAll();
}

void Shell::BindPlaces()
{
    using Key = winrt::Windows::System::VirtualKey;
    for (auto id : {L"LibraryList", L"DriveList", L"CloudList"})
        item<controls::ListView>(id).ItemClick([this](auto &&, controls::ItemClickEventArgs const &e) {
            GoTo(winrt::unbox_value<hstring>(e.ClickedItem().as<controls::Grid>().Tag()).c_str());
        });
    root.PreviewKeyDown([this](auto &&, ui::Input::KeyRoutedEventArgs const &e) {
        if (!inSettings && !popup && !packing && e.Key() == Key::L && (GetKeyState(VK_CONTROL) & 0x8000))
        {
            e.Handled(true);
            EditLocation();
        }
    });
    auto box = item<controls::TextBox>(L"Location");
    box.LostFocus(
        [](Object const &sender, auto &&) { sender.as<controls::TextBox>().Visibility(ui::Visibility::Collapsed); });
    box.PreviewKeyDown([this](Object const &sender, ui::Input::KeyRoutedEventArgs const &e) {
        if (e.Key() != Key::Enter && e.Key() != Key::Escape)
            return;
        e.Handled(true);
        auto field = sender.as<controls::TextBox>();
        auto text = std::wstring(field.Text());
        field.Visibility(ui::Visibility::Collapsed);
        list.Focus(ui::FocusState::Programmatic);
        if (e.Key() == Key::Escape || text.empty())
            return;
        if (text.size() == 2 && text[1] == L':')
            text += L'\\';
        if (text.size() >= 2 && text.front() == L'"' && text.back() == L'"')
            text = text.substr(1, text.size() - 2);
        if (!text.empty())
            GoTo(directory / fs::path(text));
    });
    LoadPlaces();
}
