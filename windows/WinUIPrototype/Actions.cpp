// Связывает команды WinUI с выделением, клавиатурой и контекстным меню.
// Обе точки входа используют одну проверку доступности команды.
#include "../Desktop/ArchiveDrop.h"
#include "../Desktop/ArchiveExport.h"
#include "Locale.h"
#include "Prompts.h"
#include "SelfExtract.h"
#include "Shell.h"
#include <shlobj.h>

namespace
{
struct Action
{
    const wchar_t *id, *label;
    bool context;
};
constexpr Action actions[] = {{L"Rename", L"Переименовать", true},
                              {L"Replace", L"Заменить файл…", true},
                              {L"External", L"Открыть в приложении", true},
                              {L"Locate", L"Перейти к папке", true},
                              {L"All", L"Извлечь всё…", false},
                              {L"SelectAll", L"Выделить всё", true},
                              {L"Convert", L"Конвертировать архивы…", true},
                              {L"ArchiveCompare", L"Сравнить архив с папкой…", false},
                              {L"HashCreate", L"Создать список SHA-256…", false},
                              {L"HashCompare", L"Сверить список SHA-256…", false},
                              {L"Batch", L"Пакетный режим", false},
                              {L"Review", L"Список изменений", false},
                              {L"Undo", L"Отменить последнее изменение", false},
                              {L"Sfx", L"Создать самораспаковывающийся EXE…", false},
                              {L"Repair", L"Восстановить ZIP…", false}};
} // namespace

void Shell::BindActions()
{
    for (auto id : {L"Add", L"Remove", L"Test", L"Save"})
        item<controls::Button>(id).Click([this, id](auto &&, auto &&) { CommandAction(id); });
    auto bar = item<controls::CommandBar>(L"Tools");
    controls::MenuFlyout context;
    auto add = [this, context](const wchar_t *id, const wchar_t *label) {
        controls::MenuFlyoutItem entry;
        entry.Text(label);
        entry.Click([this, id](auto &&, auto &&) { CommandAction(id); });
        context.Items().Append(entry);
        contextItems.emplace(id, entry);
    };
    add(L"Preview", Tr(L"Открыть"));
    add(L"Create", Tr(L"Создать архив"));
    add(L"Extract", Tr(L"Извлечь…"));
    for (auto [id, label, inMenu] : actions)
    {
        controls::AppBarButton button;
        button.Label(Tr(label));
        ui::Automation::AutomationProperties::SetAutomationId(button, id);
        button.Click([this, id](auto &&, auto &&) { CommandAction(id); });
        bar.SecondaryCommands().Append(button);
        secondary.emplace(id, button);
        if (inMenu)
            add(id, Tr(label));
    }
    add(L"Remove", Tr(L"Удалить"));
    list.ContextFlyout(context);
    list.CanDragItems(true);
    list.DragItemsStarting([this](auto &&, controls::DragItemsStartingEventArgs const &args) {
        // Передаём виртуальные файлы через IDataObject. Синхронное чтение
        // удерживает исходный архив открытым до окончания копирования.
        args.Cancel(true);
        if (Disk())
            return;
        Guard([&] {
            auto names = Selection();
            if (!catalog || names.empty())
                return;
            if (session.password.empty())
            {
                for (const auto &entry : catalog->entries)
                {
                    if (!entry.encrypted)
                        continue;
                    auto member = fs::path(entry.name).generic_wstring();
                    if (std::any_of(names.begin(), names.end(),
                                    [&](auto &n) { return member == n || member.starts_with(n + L"/"); }))
                    {
                        if (!Password())
                            return;
                        break;
                    }
                }
            }
            Handle lock(
                CreateFileW(archive.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
            winrt::check_bool(lock.value != INVALID_HANDLE_VALUE);
            if (fs::last_write_time(archive) != session.stamp || fs::file_size(archive) != session.size)
                throw std::runtime_error(Utf8(options.text(L"UpdateLocked")));
            winrt::com_ptr<IDataObject> data;
            winrt::check_hresult(
                CreateArchiveExport(options, session, catalog->entries, visible->prefix, names, data.put()));
            winrt::check_hresult(data.as<IDataObjectAsyncCapability>()->SetAsyncMode(FALSE));
            DWORD effect = 0;
            winrt::check_hresult(SHDoDragDrop(hwnd, data.get(), nullptr, DROPEFFECT_COPY, &effect));
        });
    });
    list.RightTapped([this](auto &&, ui::Input::RightTappedRoutedEventArgs const &args) {
        auto container = args.OriginalSource().try_as<ui::DependencyObject>();
        while (container && !container.try_as<controls::ListViewItem>() && container != list)
            container = ui::Media::VisualTreeHelper::GetParent(container);
        if (container == list)
            container = nullptr;
        if (!container)
        {
            list.SelectedIndex(-1);
            return;
        }
        if (!container.as<controls::ListViewItem>().IsSelected())
            list.SelectedIndex(list.IndexFromContainer(container));
    });
    list.PreviewKeyDown([this](auto &&, ui::Input::KeyRoutedEventArgs const &args) {
        using Key = winrt::Windows::System::VirtualKey;
        auto ctrl = GetKeyState(VK_CONTROL) < 0;
        auto key = args.Key();
        const wchar_t *id = key == Key::F2          ? L"Rename"
                            : key == Key::Delete    ? L"Remove"
                            : ctrl && key == Key::S ? L"Save"
                            : ctrl && key == Key::Z ? L"Undo"
                            : ctrl && key == Key::A ? L"SelectAll"
                                                    : nullptr;
        if (!id)
            return;
        args.Handled(true);
        if (!args.KeyStatus().WasKeyDown)
            CommandAction(id);
    });
    window.AppWindow().Closing([this](auto &&, winrt::Microsoft::UI::Windowing::AppWindowClosingEventArgs const &args) {
        // Command обрабатывает сообщения внутри чтения. Освобождаем окно
        // только после возврата из него, чтобы не разрушить активный сеанс.
        if (reading)
        {
            args.Cancel(true);
            previewStop.request_stop();
            return;
        }
        // Пока идёт операция этого окна, её таймер обрабатывает отмену
        // и даёт рабочему потоку убрать временные файлы перед закрытием.
        if (packing && popup)
        {
            args.Cancel(true);
            closeRequested = true;
            return;
        }
        if (popup)
        {
            args.Cancel(true);
            closeRequested = true;
            popup.Hide();
            return;
        }
        const bool keep = packing || busy || !CanLeave();
        args.Cancel(keep);
        if (!keep)
        {
            timer.Stop();
            worker.request_stop();
        }
    });
}

void Shell::UpdateActions()
{
    auto count = list.SelectedItems().Size();
    bool single = count == 1 && visible && size_t(list.SelectedIndex()) < visible->rows.size();
    bool file = single && !visible->rows[list.SelectedIndex()].folder;
    bool edit = Editable(), zip = !_wcsicmp(archive.extension().c_str(), L".zip");
    auto enable = [this](const wchar_t *id, bool value) {
        if (auto it = secondary.find(id); it != secondary.end())
            it->second.IsEnabled(value);
        if (auto it = contextItems.find(id); it != contextItems.end())
            it->second.IsEnabled(value);
    };
    item<controls::Button>(L"Add").IsEnabled(edit);
    item<controls::Button>(L"Remove").IsEnabled(edit && count);
    bool onDisk = Disk();
    bool canExtract =
        !onDisk || (file && IsDroppedArchive((directory / visible->rows[list.SelectedIndex()].name).wstring()));
    bool canCompare = canExtract;
    if (!canCompare && file)
    {
        const auto ext = fs::path(visible->rows[list.SelectedIndex()].name).extension().wstring();
        canCompare = ext.size() == 4 && (ext[1] == L'z' || ext[1] == L'Z' || ext[1] == L'r' || ext[1] == L'R') &&
                     ext[2] >= L'0' && ext[2] <= L'9' && ext[3] >= L'0' && ext[3] <= L'9';
    }
    for (auto id : {L"Extract", L"Test"})
        item<controls::Button>(id).IsEnabled(canExtract && !loading);
    enable(L"Extract", canExtract);
    enable(L"Convert", onDisk && (count > 1 || canExtract) && !loading);
    for (auto &[id, button] : secondary)
    {
        bool diskOnly = id == L"HashCreate" || id == L"HashCompare" || id == L"Convert";
        button.Visibility((onDisk == diskOnly || id == L"SelectAll" || (id == L"ArchiveCompare" && canCompare)) ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    }
    for (auto &[id, button] : contextItems)
    {
        bool diskCommand = id == L"Preview" || id == L"Create" || id == L"SelectAll" || id == L"Extract" || id == L"Convert";
        button.Visibility((onDisk ? diskCommand : id != L"Create" && id != L"Convert") ? ui::Visibility::Visible
                                                                   : ui::Visibility::Collapsed);
    }
    enable(L"Remove", edit && count);
    enable(L"Rename", edit && single);
    enable(L"Replace", edit && file);
    enable(L"Preview", single);
    enable(L"External", file && edit);
    enable(L"Locate", file && !search.Text().empty());
    enable(L"Batch", edit);
    enable(L"Review", !pending.empty());
    enable(L"Undo", !pending.empty());
    enable(L"Sfx", edit);
    enable(L"ArchiveCompare", canCompare && !loading && pending.empty() && edits.empty());
    enable(L"Repair", zip && parents.empty());
    if (auto picker = item<controls::Border>(L"ZipEncoding").Child().try_as<controls::ComboBox>())
        picker.IsEnabled(!loading && !packing && pending.empty() && edits.empty());
    auto save = item<controls::AppBarButton>(L"Save");
    save.Visibility(edit && (batch || !pending.empty() || !edits.empty()) ? ui::Visibility::Visible
                                                                          : ui::Visibility::Collapsed);
    save.Label(pending.empty() ? std::wstring(Tr(L"Сохранить"))
                               : Tr(L"Сохранить (") + std::to_wstring(pending.size()) + L")");
    save.IsEnabled(!pending.empty() || !edits.empty());
    secondary.at(L"Batch").Label(batch ? Tr(L"Отключить пакетный режим") : Tr(L"Включить пакетный режим"));
}

void Shell::CommandAction(std::wstring_view name)
{
    if (!visible || !catalog)
        return;
    auto key = std::wstring(name);
    if (secondary.contains(key) && !secondary.at(key).IsEnabled())
        return;
    if (name == L"Convert" && Disk())
    {
        // Закрываем меню команд до запуска модального диалога.
        root.DispatcherQueue().TryEnqueue([this] { Guard([this] { ConvertBatch(); }); });
        return;
    }
    Guard([&] {
        if (name == L"ArchiveCompare")
        {
            Hashes(name);
            return;
        }
        if (Disk() && name != L"Preview" && name != L"SelectAll")
        {
            if (name == L"HashCreate" || name == L"HashCompare")
            {
                Hashes(name);
                return;
            }
            if (name == L"Create" || name == L"Save")
            {
                Create();
                return;
            }
            if ((name == L"Test" || name == L"Extract") && list.SelectedItems().Size() == 1)
            {
                auto job = std::make_shared<Operation>();
                job->options = options;
                job->source = directory / visible->rows.at(list.SelectedIndex()).name;
                if (!IsDroppedArchive(job->source.wstring()))
                    return;
                if (name == L"Test")
                {
                    job->test = true;
                    Progress(*job);
                    return;
                }
                auto dest = Pick(hwnd, true, false);
                if (!dest.empty())
                {
                    job->output = dest / job->source.filename();
                    StartTransfer(job);
                }
            }
            return;
        }
        if (name == L"Preview")
            Enter();
        else if (name == L"SelectAll")
            list.SelectAll();
        else if (name == L"External")
            ShowExternal();
        else if (name == L"Extract" || name == L"All")
            Extract(name == L"All");
        else if (name == L"Locate")
        {
            auto member = visible->rows.at(list.SelectedIndex()).name;
            Navigate(member.substr(0, member.find_last_of(L"/") + 1));
        }
        else if (name == L"Test" || name == L"Repair")
        {
            Operation job;
            job.options = options;
            job.source = archive;
            job.password = session.password;
            job.test = name == L"Test";
            job.repair = !job.test;
            if (Progress(job) && job.repair)
                OpenNew(job.published);
        }
        else if (name == L"Sfx")
        {
            if (session.password.empty() &&
                std::any_of(catalog->entries.begin(), catalog->entries.end(), [](auto &e) { return e.encrypted; }) &&
                !Password())
                return;
            ConvertSfx(archive, false);
        }
        else
            Edit(name);
    });
}