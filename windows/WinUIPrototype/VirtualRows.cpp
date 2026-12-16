// Виртуальная коллекция индексов для WinUI. Ни строки имён, ни объекты
// XAML не создаются заранее для всех записей большого каталога.
#include "../../shared/formats.h"
#include "Locale.h"
#include "Shell.h"
#include <shlwapi.h>
#include <winrt/Microsoft.UI.Xaml.Data.h>

namespace
{
using namespace winrt::Windows::Foundation::Collections;
struct Cursor : winrt::implements<Cursor, IIterator<Object>>
{
    uint32_t position{}, count;
    explicit Cursor(uint32_t size) : count(size)
    {
    }
    bool HasCurrent() const
    {
        return position < count;
    }
    Object Current() const
    {
        if (!HasCurrent())
            throw winrt::hresult_out_of_bounds();
        return winrt::box_value(position);
    }
    bool MoveNext()
    {
        if (HasCurrent())
            ++position;
        return HasCurrent();
    }
    uint32_t GetMany(winrt::array_view<Object> values)
    {
        uint32_t n = 0;
        while (n < values.size() && HasCurrent())
            values[n++] = winrt::box_value(position++);
        return n;
    }
};
struct Indices : winrt::implements<Indices, IVector<Object>, IVectorView<Object>, IIterable<Object>>
{
    uint32_t count;
    explicit Indices(uint32_t size) : count(size)
    {
    }
    // IVector сообщает ListView о произвольном доступе без перечисления всех записей.
    IVectorView<Object> GetView()
    {
        return this->get_strong().as<IVectorView<Object>>();
    }
    void SetAt(uint32_t, Object const &)
    {
        throw winrt::hresult_illegal_method_call();
    }
    void InsertAt(uint32_t, Object const &)
    {
        throw winrt::hresult_illegal_method_call();
    }
    void RemoveAt(uint32_t)
    {
        throw winrt::hresult_illegal_method_call();
    }
    void Append(Object const &)
    {
        throw winrt::hresult_illegal_method_call();
    }
    void RemoveAtEnd()
    {
        throw winrt::hresult_illegal_method_call();
    }
    void Clear()
    {
        throw winrt::hresult_illegal_method_call();
    }
    void ReplaceAll(winrt::array_view<Object const>)
    {
        throw winrt::hresult_illegal_method_call();
    }
    uint32_t Size() const
    {
        return count;
    }
    Object GetAt(uint32_t i) const
    {
        if (i >= count)
            throw winrt::hresult_out_of_bounds();
        return winrt::box_value(i);
    }
    bool IndexOf(Object const &value, uint32_t &i) const
    {
        i = winrt::unbox_value_or<uint32_t>(value, UINT32_MAX);
        return i < count;
    }
    uint32_t GetMany(uint32_t start, winrt::array_view<Object> values) const
    {
        uint32_t n = 0;
        while (n < values.size() && start < count)
            values[n++] = GetAt(start++);
        return n;
    }
    IIterator<Object> First() const
    {
        return winrt::make<Cursor>(count);
    }
};
// Выделение хранится в ListView. У виртуализированной строки меняется индекс,
// поэтому обработчики привязаны к контейнеру, а не к исходной записи.
void UpdateMark(const controls::ListViewItem &item)
{
    auto row = item.ContentTemplateRoot().try_as<controls::Grid>();
    if (!row)
        return;
    auto cells = row.Children();
    auto mark = cells.GetAt(5).as<controls::CheckBox>();
    bool selected = item.IsSelected();
    bool show = mark.IsEnabled() && (selected || winrt::unbox_value_or<bool>(item.Tag(), false));
    mark.IsChecked(selected);
    // Область нажатия остаётся на месте даже при быстром щелчке до следующего кадра.
    mark.Opacity(show ? 1.0 : 0.0);
    cells.GetAt(0).Visibility(show ? ui::Visibility::Collapsed : ui::Visibility::Visible);
}

void PrepareMark(const controls::ListView &list, const controls::ListViewItem &item, const controls::CheckBox &mark,
                 bool disk, const std::wstring &name)
{
    if (!item.Tag() && disk)
    {
        item.Tag(winrt::box_value(false));
        item.PointerEntered([](const Object &sender, auto &&) {
            auto target = sender.as<controls::ListViewItem>();
            target.Tag(winrt::box_value(true));
            UpdateMark(target);
        });
        item.PointerExited([](const Object &sender, auto &&) {
            auto target = sender.as<controls::ListViewItem>();
            target.Tag(winrt::box_value(false));
            UpdateMark(target);
        });
        item.RegisterPropertyChangedCallback(
            controls::Primitives::SelectorItem::IsSelectedProperty(),
            [](const ui::DependencyObject &sender, auto &&) { UpdateMark(sender.as<controls::ListViewItem>()); });
    }
    mark.Visibility(disk ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    mark.IsEnabled(disk);
    if (disk)
    {
        ui::Automation::AutomationProperties::SetName(mark, name);
        if (!mark.Tag())
        {
            mark.Tag(winrt::box_value(true));
            mark.DoubleTapped([](auto &&, const ui::Input::DoubleTappedRoutedEventArgs &e) { e.Handled(true); });
            mark.Click([weak = winrt::make_weak(list)](const Object &sender, auto &&) {
                auto view = weak.get();
                if (!view)
                    return;
                auto node = sender.as<ui::DependencyObject>();
                while (node && !node.try_as<controls::ListViewItem>())
                    node = ui::Media::VisualTreeHelper::GetParent(node);
                if (!node)
                    return;
                auto index = view.IndexFromContainer(node);
                if (index < 0)
                    return;
                ui::Data::ItemIndexRange range(index, 1);
                if (sender.as<controls::CheckBox>().IsChecked().Value())
                    view.SelectRange(range);
                else
                    view.DeselectRange(range);
            });
        }
    }
    UpdateMark(item);
}
} // namespace

Object VirtualIndices(uint32_t count)
{
    return winrt::make<Indices>(count);
}

void Shell::Prepare(controls::ContainerContentChangingEventArgs const &args)
{
    auto i = args.ItemIndex();
    auto row = args.ItemContainer().ContentTemplateRoot().try_as<controls::Grid>();
    if (!row)
        return;
    if (args.InRecycleQueue())
    {
        if (args.ItemContainer().Tag())
            args.ItemContainer().Tag(winrt::box_value(false));
        auto icon = row.Children().GetAt(0).as<controls::Image>();
        icon.Tag(nullptr);
        icon.Source(nullptr);
        return;
    }
    if (!visible || size_t(i) >= visible->rows.size())
        return;
    const auto &entry = visible->rows[i];
    LayoutDate(row);
    auto cells = row.Children();
    auto name = entry.folder ? entry.name : entry.name.substr(visible->prefix.size());
    auto ext = fs::path(name).extension().wstring();
    if (!ext.empty())
        ext.erase(0, 1);
    if (const auto *format = zylFormatForPath(name.c_str()); !entry.folder && format)
        ext = format->ext;
    CharUpperBuffW(ext.data(), DWORD(ext.size()));
    FileImage(cells.GetAt(0).as<controls::Image>(), entry, false);
    cells.GetAt(1).as<controls::TextBlock>().Text(name);
    wchar_t day[32] = L"—";
    if (auto d = entry.modifiedDay)
        swprintf_s(day, L"%02u.%02u.%04u", d % 100, (d / 100) % 100, d / 10000);
    cells.GetAt(2).as<controls::TextBlock>().Text(day);
    cells.GetAt(3).as<controls::TextBlock>().Text(entry.folder ? Tr(L"Папка") : ext.empty() ? Tr(L"Файл") : ext);
    cells.GetAt(4).as<controls::TextBlock>().Text(entry.folder ? L"" : LocalSize(entry.size));
    ui::Automation::AutomationProperties::SetName(args.ItemContainer(), name);
    PrepareMark(list, args.ItemContainer().as<controls::ListViewItem>(), cells.GetAt(5).as<controls::CheckBox>(),
                Disk(), name);
    args.Handled(true);
}

// Замеряем текст в единицах WinUI, сохраняя имя архива при изменении ширины окна.
static std::wstring CompactArchivePath(const fs::path &path, double width)
{
    auto full = path.wstring();
    controls::TextBlock probe;
    auto fits = [&](const std::wstring &text) {
        probe.Text(text);
        probe.Measure({1000000.f, 64.f});
        return probe.DesiredSize().Width <= width;
    };
    if (fits(full))
        return full;
    const auto name = path.filename().wstring();
    std::wstring suffix = L"…\\" + name;
    if (!fits(suffix))
    {
        if (fits(name))
            return name;
        suffix = L"…" + path.extension().wstring();
        full = path.stem().wstring();
    }
    else
    {
        full = path.parent_path().wstring();
    }
    size_t low = 0, high = full.size();
    auto candidate = [&](size_t n) {
        if (n && IS_HIGH_SURROGATE(full[n - 1]))
            --n;
        return full.substr(0, n) + suffix;
    };
    while (low < high)
    {
        auto mid = (low + high + 1) / 2;
        if (fits(candidate(mid)))
            low = mid;
        else
            high = mid - 1;
    }
    return candidate(low);
}

void Shell::ArchiveAddress()
{
    auto address = item<controls::Border>(L"Address");
    auto path = fs::absolute(parents.empty() ? archive : parents.front());
    for (size_t i = 1; i < parents.size(); ++i)
        path /= parents[i].filename();
    if (!parents.empty())
        path /= archive.filename();
    controls::ToolTipService::SetToolTip(address, winrt::box_value(hstring(path.wstring())));
    auto parts = winrt::single_threaded_vector<Object>();
    auto bar = item<controls::BreadcrumbBar>(L"Path");
    parts.Append(winrt::box_value(hstring(CompactArchivePath(path, bar.ActualWidth() - 24))));
    for (const auto &part : fs::path(visible->prefix))
        if (!part.empty())
            parts.Append(winrt::box_value(hstring(part.wstring())));
    bar.ItemsSource(parts);
}

void Shell::Display(std::shared_ptr<ViewData> view, bool complete)
{
    visible = std::move(view);
    const auto n = uint32_t(visible->rows.size());
    list.IsEnabled(complete);
    list.ItemsSource(VirtualIndices(n));
    item<controls::Grid>(L"Browser").Visibility(ui::Visibility::Visible);

    item<controls::TextBlock>(L"Count").Text(complete ? Tr(L"Элементов: ") + std::to_wstring(n)
                                                      : Tr(L"Чтение архива…"));
    if (Disk())
        DiskHeader();
    else
    {
        ArchiveAddress();
        item<controls::TextBlock>(L"Size").Text(std::wstring(Tr(L"Архив: ")) + LocalSize(session.size));
        item<controls::Button>(L"Up").IsEnabled(complete);
    }
    HighlightPlace();
    Panels();
    Inspect();

    list.UpdateLayout();
    // Метка бенчмарка доступна только после создания первого контейнера.
    if (!n || list.ContainerFromIndex(0))
    {
        SetPropW(hwnd, L"ZylRows", reinterpret_cast<HANDLE>(uintptr_t(n)));
        if (complete)
            SetPropW(hwnd, L"ZylComplete", HANDLE(1));
    }
}
