// Выбор списка SHA-256 и фоновая сверка текущей папки через команду hash.
// Закрытие диалога останавливает дочернее задание до освобождения временных
// файлов.
#include "../Desktop/Process.h"
#include "Locale.h"
#include "Prompts.h"
#include "Shell.h"
#include <shobjidl.h>
#include <winrt/Windows.Data.Json.h>
#include "WorkerApartment.h"

namespace
{
fs::path PickList(HWND owner, const fs::path &folder, bool create)
{
    auto dialog = winrt::create_instance<IFileDialog>(create ? CLSID_FileSaveDialog : CLSID_FileOpenDialog);
    COMDLG_FILTERSPEC filter{L"SHA-256 (*.json)", L"*.json"};
    winrt::check_hresult(dialog->SetFileTypes(1, &filter));
    winrt::check_hresult(dialog->SetDefaultExtension(L"json"));
    winrt::check_hresult(dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR |
                                            (create ? FOS_NOREADONLYRETURN : FOS_FILEMUSTEXIST)));
    winrt::com_ptr<IShellItem> start;
    auto parent = folder.parent_path();
    if (SUCCEEDED(SHCreateItemFromParsingName(parent.c_str(), nullptr, IID_PPV_ARGS(start.put()))))
        winrt::check_hresult(dialog->SetFolder(start.get()));
    if (create)
        winrt::check_hresult(dialog->SetFileName((folder.filename().wstring() + L".sha256.json").c_str()));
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
                       std::stop_token stop)
{
    HashWorkspace stage;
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
    if (create)
        args.push_back(L"-create-manifest");
    else
        args.insert(args.end(), {L"-compare", list.wstring()});
    args.push_back(folder.wstring());
    Command(exe, args, stage.path, L"", out, nullptr, UINT64_MAX, stop);
    if (stop.stop_requested())
        return {};
    if (!create)
        return CompareResult(out);
    // Сначала копируем в соседний временный файл, затем публикуем без замены.
    HashWorkspace destination{Workspace(list.parent_path())};
    auto candidate = destination.path / L"list.json";
    fs::copy_file(out, candidate);
    if (stop.stop_requested())
        return {};
    if (!MoveFileW(candidate.c_str(), list.c_str()))
        winrt::throw_last_error();
    return std::wstring(Tr(L"Список сохранён")) + L"\n" + list.wstring();
}
} // namespace

void Shell::Hashes(bool create)
{
    auto path = PickList(hwnd, directory, create);
    if (path.empty())
        return;
    controls::StackPanel panel;
    panel.Spacing(12);
    auto text = PromptText(directory.wstring());
    controls::ScrollViewer scroll;
    scroll.MaxHeight(340);
    scroll.Content(text);
    controls::ProgressBar progress;
    progress.IsIndeterminate(true);
    panel.Children().Append(scroll);
    panel.Children().Append(progress);
    ShowDialog(Tr(create ? L"Создать список SHA-256…" : L"Сверить список SHA-256…"), panel);
    popup.CloseButtonText(Tr(L"Отмена"));
    auto task = std::make_shared<std::jthread>([exe = options.home / L"zyl.exe", dir = directory, path, create,
                                                queue = root.DispatcherQueue(), weak = winrt::make_weak(popup), text,
                                                progress](std::stop_token stop) {
        std::wstring result;
        try
        {
            WorkerApartment apartment;
            result = RunHashes(exe, dir, path, create, stop);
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
            queue.TryEnqueue([weak, text, progress, result = std::move(result)] {
                if (auto dialog = weak.get())
                {
                    progress.Visibility(ui::Visibility::Collapsed);
                    text.Text(hstring(result));
                    dialog.CloseButtonText(Tr(L"Закрыть"));
                }
            });
    });
    popup.Closing([task](auto &&, auto &&) { task->request_stop(); });
}
