// Создание списка SHA-256 и фоновая сверка папки со списком или открытым архивом.
// Закрытие диалога останавливает дочернее задание до освобождения временных
// файлов.
#include "../Desktop/Process.h"
#include "Locale.h"
#include "Prompts.h"
#include "Shell.h"
#include <shobjidl.h>
#include <shlwapi.h>
#include <winrt/Windows.Data.Json.h>
#include "WorkerApartment.h"

namespace
{
fs::path PickList(HWND owner, const fs::path &folder, bool create, bool report = false)
{
    auto dialog = winrt::create_instance<IFileDialog>(create ? CLSID_FileSaveDialog : CLSID_FileOpenDialog);
    COMDLG_FILTERSPEC filter{report ? L"JSON (*.json)" : L"SHA-256 (*.json)", L"*.json"};
    winrt::check_hresult(dialog->SetFileTypes(1, &filter));
    winrt::check_hresult(dialog->SetDefaultExtension(L"json"));
    winrt::check_hresult(dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR |
                                            (create ? FOS_NOREADONLYRETURN : FOS_FILEMUSTEXIST)));
    winrt::com_ptr<IShellItem> start;
    auto parent = folder.parent_path();
    if (SUCCEEDED(SHCreateItemFromParsingName(parent.c_str(), nullptr, IID_PPV_ARGS(start.put()))))
        winrt::check_hresult(dialog->SetFolder(start.get()));
    if (create)
        winrt::check_hresult(dialog->SetFileName((folder.filename().wstring() +
                                                 (report ? L".compare.json" : L".sha256.json")).c_str()));
    auto result = dialog->Show(owner);
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return {};
    winrt::check_hresult(result);
    winrt::com_ptr<IShellItem> file;
    winrt::check_hresult(dialog->GetResult(file.put()));
    PWSTR path{};
    winrt::check_hresult(file->GetDisplayName(SIGDN_FILESYSPATH, &path));
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> cleanup(path, CoTaskMemFree);
    if (create && fs::exists(path))
        throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_FILE_EXISTS));
    return path;
}

struct HashWorkspace
{
    fs::path path = Workspace(fs::temp_directory_path());
    ~HashWorkspace()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
        if (ec)
            OutputDebugStringW(path.c_str());
    }
};

// Публикуем готовый JSON без замены существующего файла даже при гонке после выбора пути.
void PublishJSON(const fs::path &source, const fs::path &target, std::stop_token stop)
{
    HashWorkspace destination{Workspace(target.parent_path())};
    auto candidate = destination.path / L"list.json";
    fs::copy_file(source, candidate);
    if (!stop.stop_requested() && !MoveFileW(candidate.c_str(), target.c_str()))
        winrt::throw_last_error();
}

// Сохраняем исходный полный отчёт, а не сокращённый текст диалога.
// Временная папка живёт до закрытия диалога и завершения копирования.
void BindExport(controls::ContentDialog const &dialog, HWND owner, const fs::path &archive,
                std::shared_ptr<HashWorkspace> stage, controls::TextBlock const &text)
{
    dialog.PrimaryButtonText(Tr(L"Сохранить отчёт…"));
    dialog.PrimaryButtonClick([owner, archive, stage, text](auto const &sender, controls::ContentDialogButtonClickEventArgs const &args) {
        args.Cancel(true);
        try
        {
            auto target = PickList(owner, archive, true, true);
            if (target.empty())
                return;
            auto queue = sender.DispatcherQueue();
            auto weak = winrt::make_weak(sender);
            sender.IsPrimaryButtonEnabled(false);
            auto saving = std::make_shared<std::jthread>([stage, target, queue, weak, text](std::stop_token stop) {
                std::wstring error;
                try
                {
                    PublishJSON(stage->path / L"report.json", target, stop);
                }
                catch (...)
                {
                    error = winrt::to_message();
                }
                if (!stop.stop_requested())
                    queue.TryEnqueue([weak, text, error, target] {
                        if (auto current = weak.get())
                        {
                            current.IsPrimaryButtonEnabled(true);
                            if (error.empty())
                                current.PrimaryButtonText(L"");
                            text.Text(hstring((error.empty() ? target.wstring() : error) + L"\n\n" + text.Text().c_str()));
                        }
                    });
            });
            sender.Closing([saving](auto &&, auto &&) { saving->request_stop(); });
        }
        catch (...)
        {
            sender.IsPrimaryButtonEnabled(true);
            text.Text(winrt::to_message() + L"\n\n" + text.Text());
        }
    });
}

std::wstring CompareResult(const fs::path &file)
{
    auto report = winrt::Windows::Data::Json::JsonObject::Parse(hstring(Wide(ReadBytes(file))));
    std::wstring text = Tr(L"Совпали");
    text += L"  " + std::to_wstring(static_cast<uint64_t>(report.GetNamedNumber(L"Matched")));
    std::wstring details;
    for (auto [key, label] :
         {std::pair{L"Changed", L"Изменены"}, std::pair{L"Missing", L"Отсутствуют"}, std::pair{L"Extra", L"Лишние"}})
    {
        auto paths = report.GetNamedArray(key);
        text += L"\n" + std::wstring(Tr(label)) + L"  " + std::to_wstring(paths.Size());
        if (!paths.Size())
            continue;
        details += L"\n\n" + std::wstring(Tr(label));
        // Большие расхождения не должны перегружать текстовую разметку WinUI.
        constexpr uint32_t maxPaths = 100;
        for (uint32_t i = 0; i < std::min(maxPaths, paths.Size()); ++i)
            details += L"\n" + std::wstring(paths.GetStringAt(i));
        if (paths.Size() > maxPaths)
            details += L"\n… +" + std::to_wstring(paths.Size() - maxPaths);
    }
    return text + details;
}

std::wstring RunHashes(const fs::path &exe, const fs::path &folder, const fs::path &list, bool create,
                       std::optional<unsigned> archivePage, bool editable, const std::wstring &password, const HashWorkspace &stage,
                       std::stop_token stop)
{
    // Нельзя включать собственные потоки stdout и stderr в контрольный список.
    for (auto dir = stage.path.parent_path(); !dir.empty(); dir = dir.parent_path())
    {
        if (fs::equivalent(dir, folder))
            throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_DIRECTORY),
                                       hstring(Tr(L"Выберите папку вне временного каталога Zyl")));
        if (dir == dir.root_path())
            break;
    }
    auto out = stage.path / L"report.json";
    std::vector<std::wstring> args{L"hash"};
    if (archivePage)
    {
        args = {L"compare", L"-cp", std::to_wstring(*archivePage)};
        if (editable && password.empty())
            args.insert(args.end(), {L"-plan", (stage.path / L"update.plan").wstring()});
        if (!password.empty())
            args.push_back(L"-password");
        args.insert(args.end(), {L"--", list.wstring()});
    }
    else if (create)
        args.push_back(L"-create-manifest");
    else
        args.insert(args.end(), {L"-compare", list.wstring()});
    args.push_back(folder.wstring());
    Command(exe, args, stage.path, password, out, nullptr, UINT64_MAX, stop);
    if (stop.stop_requested())
        return {};
    if (!create)
        return CompareResult(out);
    PublishJSON(out, list, stop);
    return std::wstring(Tr(L"Список сохранён")) + L"\n" + list.wstring();
}
} // namespace

void Shell::Hashes(std::wstring_view action)
{
    bool create = action == L"HashCreate";
    bool compare = action == L"ArchiveCompare";
    const bool disk = Disk();
    const auto index = list.SelectedIndex();
    if (compare && disk && (index < 0 || static_cast<size_t>(index) >= visible->rows.size()))
        return;
    auto path = compare ? (disk ? directory / visible->rows[index].name : archive)
                        : PickList(hwnd, directory, create);
    if (path.empty())
        return;
    auto folder = compare ? Pick(hwnd, true, false) : directory;
    if (folder.empty())
        return;
    controls::StackPanel panel;
    panel.Spacing(12);
    auto text = PromptText(folder.wstring());
    controls::ScrollViewer scroll;
    scroll.MaxHeight(340);
    scroll.Content(text);
    controls::ProgressBar progress;
    progress.IsIndeterminate(true);
    panel.Children().Append(scroll);
    panel.Children().Append(progress);
    controls::PasswordBox secret;
    secret.Header(winrt::box_value(hstring(options.text(L"PasswordHint"))));
    secret.Visibility(ui::Visibility::Collapsed);
    panel.Children().Append(secret);
    ShowDialog(Tr(compare ? L"Сравнить архив с папкой…" : create ? L"Создать список SHA-256…" : L"Сверить список SHA-256…"), panel);
    popup.CloseButtonText(Tr(L"Отмена"));
    const auto page = compare ? std::optional<unsigned>(disk ? 0 : session.codePage) : std::nullopt;
    // Повтор использует тот же архив и папку, даже если выделение успело измениться.
    bool editable = compare && !disk && Editable() && !_wcsicmp(path.extension().c_str(), L".zip");
    auto start = [this, editable, owner = hwnd, exe = options.home / L"zyl.exe", dir = folder, path, create, page,
                  text, progress, secret, unlock = options.text(L"Unlock")](controls::ContentDialog const &dialog,
                                                                          std::wstring password) {
        secret.Visibility(ui::Visibility::Collapsed);
        dialog.SecondaryButtonText(L"");
        dialog.CloseButtonText(Tr(L"Отмена"));
        progress.Visibility(ui::Visibility::Visible);
        text.Text(hstring(dir.wstring()));
        auto task = std::make_shared<std::jthread>([this, editable, owner, exe, dir, path, create, page, password = std::move(password),
                                                    queue = dialog.DispatcherQueue(), weak = winrt::make_weak(dialog),
                                                    text, progress, secret, unlock](std::stop_token stop) {
            std::wstring result;
            std::shared_ptr<HashWorkspace> report;
            try
            {
                WorkerApartment apartment;
                auto stage = std::make_shared<HashWorkspace>();
                result = RunHashes(exe, dir, path, create, page, editable, password, *stage, stop);
                if (page && !result.empty())
                {
                    result = path.filename().wstring() + L"\n" + dir.wstring() + L"\n\n" + result;
                    report = std::move(stage);
                }
            }
            catch (const winrt::hresult_error &e)
            {
                result = e.message();
            }
            catch (const std::exception &e)
            {
                result = Wide(e.what());
            }
            if (!stop.stop_requested())
                queue.TryEnqueue([this, dir, weak, text, progress, owner, path, report, page, secret, unlock, result = std::move(result)] {
                    if (auto dialog = weak.get())
                    {
                        progress.Visibility(ui::Visibility::Collapsed);
                        text.Text(hstring(result));
                        dialog.CloseButtonText(Tr(L"Закрыть"));
                        if (report)
                        {
                            BindExport(dialog, owner, path, report, text);
                            std::error_code ec;
                            if (fs::exists(report->path / L"update.plan", ec))
                            {
                                dialog.SecondaryButtonText(Tr(L"Обновить ZIP…"));
                                dialog.Closed([this, report, path, dir](auto &&, const controls::ContentDialogClosedEventArgs &e) {
                                    if (e.Result() == controls::ContentDialogResult::Secondary)
                                        root.DispatcherQueue().TryEnqueue([this, report, path, dir] {
                                            Guard([&] { SelectZIPChanges(path, dir, std::shared_ptr<const fs::path>(report, &report->path)); });
                                        });
                                });
                            }
                        }
                        else if (page && (StrStrIW(result.c_str(), L"password") || StrStrIW(result.c_str(), L"парол") ||
                                          StrStrIW(result.c_str(), L"encrypted")))
                        {
                            text.Text(hstring(path.filename().wstring()));
                            secret.Visibility(ui::Visibility::Visible);
                            dialog.SecondaryButtonText(hstring(unlock));
                            secret.Focus(ui::FocusState::Programmatic);
                        }
                    }
                });
        });
        dialog.Closing([task](auto &&, auto &&) { task->request_stop(); });
    };
    popup.SecondaryButtonClick([start, secret](auto const &sender, controls::ContentDialogButtonClickEventArgs const &args) {
        if (secret.Visibility() != ui::Visibility::Visible)
            return;
        args.Cancel(true);
        if (secret.Password().empty())
            return;
        std::wstring password = secret.Password().c_str();
        secret.Password(L"");
        start(sender, std::move(password));
    });
    start(popup, compare && !disk ? session.password : std::wstring{});
}
