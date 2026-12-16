// Выбор конкретных операций из отчёта SHA-256. Списки WinUI виртуализируют
// строки, а удаление требует отдельного выбора и подтверждения перед записью.
#include "Shell.h"
#include "Locale.h"
#include "Prompts.h"
#include "../Desktop/Process.h"
#include <winrt/Windows.Data.Json.h>
#include <array>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
#include <winrt/Microsoft.UI.Composition.h>

namespace
{
using namespace winrt::Windows::Data::Json;

struct ChangeGroup
{
    const wchar_t *reportKey;
    const wchar_t *action;
    const wchar_t *label;
    controls::ListView rows;
    JsonArray paths{nullptr};
};

JsonArray Selected(const ChangeGroup &group)
{
    JsonArray result;
    for (const auto &item : group.rows.SelectedItems())
        result.Append(group.paths.GetAt(winrt::unbox_value<uint32_t>(item)));
    return result;
}
}

void Shell::SelectZIPChanges(const fs::path &source, const fs::path &dir, std::shared_ptr<const fs::path> plan)
{
    if (!Editable() || source != archive || archiveLocks.empty() || !pending.empty() || !edits.empty() || popup)
        return;
    auto report = JsonObject::Parse(hstring(Wide(ReadBytes(*plan / L"report.json"))));
    std::array<ChangeGroup, 3> groups{{
        {L"Changed", L"Replace", L"Заменить", {}},
        {L"Extra", L"Add", L"Добавить", {}},
        {L"Missing", L"Delete", L"Удалить", {}}
    }};
    controls::StackPanel panel;
    panel.Spacing(10);
    panel.Children().Append(PromptText(source.filename().wstring() + L"\n" + dir.wstring()));
    controls::ComboBox mode;
    mode.HorizontalAlignment(ui::HorizontalAlignment::Stretch);
    panel.Children().Append(mode);
    controls::Grid body;
    // Виртуализированный список готовит дополнительные строки по обе стороны
    // видимой области. Они не должны перекрывать выбор группы или счётчик.
    constexpr double listHeight = 6 * 40;
    body.Height(listHeight);
    // Отсекаем дочерние визуальные элементы на уровне композитора.
    auto visual = ui::Hosting::ElementCompositionPreview::GetElementVisual(body);
    visual.Clip(visual.Compositor().CreateInsetClip());
    auto itemsPanel = ui::Markup::XamlReader::Load(
        LR"(<ItemsPanelTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"><ItemsStackPanel CacheLength="0"/></ItemsPanelTemplate>)")
        .as<controls::ItemsPanelTemplate>();
    panel.Children().Append(body);
    controls::TextBlock count;
    panel.Children().Append(count);
    auto rowTemplate = ui::Markup::XamlReader::Load(
        LR"(<DataTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"><TextBlock TextTrimming="CharacterEllipsis" VerticalAlignment="Center"/></DataTemplate>)")
        .as<ui::DataTemplate>();
    int first = -1;
    for (int i = 0; i < 3; ++i)
    {
        auto &group = groups[i];
        auto paths = group.paths = report.GetNamedArray(group.reportKey);
        mode.Items().Append(winrt::box_value(hstring(std::wstring(Tr(group.label)) + L" (" +
                                                    std::to_wstring(paths.Size()) + L")")));
        if (first < 0 && paths.Size())
            first = i;
        group.rows.MinHeight(0);
        group.rows.Height(listHeight);
        group.rows.ItemsPanel(itemsPanel);
        group.rows.ItemTemplate(rowTemplate);
        group.rows.ContainerContentChanging([paths](auto &&, const controls::ContainerContentChangingEventArgs &args) {
            if (args.InRecycleQueue() || uint32_t(args.ItemIndex()) >= paths.Size())
                return;
            auto text = args.ItemContainer().ContentTemplateRoot().try_as<controls::TextBlock>();
            if (!text)
                return;
            auto name = paths.GetStringAt(args.ItemIndex());
            text.Text(name);
            ui::Automation::AutomationProperties::SetName(args.ItemContainer(), name);
            controls::ToolTipService::SetToolTip(text, winrt::box_value(name));
            args.Handled(true);
        });
        group.rows.SelectionMode(controls::ListViewSelectionMode::Multiple);
        group.rows.ItemsSource(VirtualIndices(paths.Size()));
        group.rows.Visibility(ui::Visibility::Collapsed);
        body.Children().Append(group.rows);
    }
    if (first < 0)
    {
        Dialog(Tr(L"Обновить ZIP…"), options.text(L"NoChange"));
        return;
    }
    mode.SelectionChanged([groups](const Object &sender, auto &&) {
        auto index = sender.as<controls::ComboBox>().SelectedIndex();
        for (int i = 0; i < 3; ++i)
            groups[i].rows.Visibility(index == i ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    });
    mode.SelectedIndex(first);
    count.Text(hstring(std::wstring(Tr(L"Выбрано: ")) + L"0"));
    ShowDialog(Tr(L"Обновить ZIP…"), panel);
    popup.PrimaryButtonText(Tr(L"Сохранить"));
    popup.IsPrimaryButtonEnabled(false);
    popup.CloseButtonText(Tr(L"Отмена"));
    auto total = std::make_shared<int>(0);
    for (auto &group : groups)
        group.rows.SelectionChanged([total, count, weak = winrt::make_weak(popup)](auto &&, const controls::SelectionChangedEventArgs &e) {
            *total += int(e.AddedItems().Size()) - int(e.RemovedItems().Size());
            count.Text(hstring(std::wstring(Tr(L"Выбрано: ")) + std::to_wstring(*total)));
            if (auto dialog = weak.get())
                dialog.IsPrimaryButtonEnabled(*total > 0);
        });
    popup.Closed([this, groups, source, dir, plan = std::move(plan)](auto &&, const controls::ContentDialogClosedEventArgs &e) {
        if (e.Result() != controls::ContentDialogResult::Primary)
            return;
        JsonObject selection;
        for (const auto &group : groups)
            selection.Insert(group.action, Selected(group));
        root.DispatcherQueue().TryEnqueue([this, selection, source, dir, plan] {
            Guard([&] {
                if (!Editable() || source != archive || archiveLocks.empty() || popup)
                    return;
                auto removed = selection.GetNamedArray(L"Delete").Size();
                if (removed && !ConfirmAction(root, Tr(L"Удалить из ZIP?"),
                    source.filename().wstring() + L"\n" + Tr(L"Выбрано: ") + std::to_wstring(removed), Tr(L"Удалить")))
                    return;
                ApplyZIPChanges(dir, plan, Utf8(selection.Stringify().c_str()));
            });
        });
    });
}
