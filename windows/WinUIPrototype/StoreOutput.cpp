// Выбор доступной папки для готовых результатов Microsoft Store.
// Работает в STA без повышения прав. Повторный выбор не запускает кодек заново.
// Имена и относительная структура сохраняются, чужие файлы не заменяются.
#include "ProtectedOutput.h"
#include "../Publish/Output.h"
#include <shobjidl.h>
#include <winrt/base.h>

namespace protected_output
{
namespace
{
fs::path PickWritableFolder(HWND owner, const Options &options, const std::wstring &title)
{
    auto picker = winrt::create_instance<IFileOpenDialog>(CLSID_FileOpenDialog);
    winrt::check_hresult(picker->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                                           FOS_DONTADDTORECENT | FOS_NOCHANGEDIR));
    winrt::check_hresult(picker->SetTitle(title.c_str()));
    winrt::check_hresult(picker->SetOkButtonLabel(options.text(L"PickFolder").c_str()));
    winrt::check_hresult(picker->Show(owner && IsWindowVisible(owner) ? owner : nullptr));
    winrt::com_ptr<IShellItem> selected;
    winrt::check_hresult(picker->GetResult(selected.put()));
    PWSTR raw = nullptr;
    winrt::check_hresult(selected->GetDisplayName(SIGDN_FILESYSPATH, &raw));
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> name(raw, CoTaskMemFree);
    return fs::path(name.get());
}
} // namespace

fs::path SaveElsewhere(Operation &job, const Moves &files, const fs::path &requested, HWND owner, bool contents)
{
    const auto base = contents ? requested : requested.parent_path();
    auto title = job.options.text(L"ChooseWritableFolder");
    while (WaitForSingleObject(job.cancel.value, 0) == WAIT_TIMEOUT)
    {
        auto folder = PickWritableFolder(owner, job.options, title);
        Moves plan;
        plan.reserve(files.size());
        for (const auto &[source, target] : files)
        {
            auto name = target.lexically_relative(base);
            if (name.empty() || name == L"." || *name.begin() == L"..")
                throw winrt::hresult_invalid_argument();
            plan.emplace_back(source, folder / name);
        }
        try
        {
            Output(nullptr, job.cancel.value).Run(plan, folder);
            return contents ? folder : folder / requested.filename();
        }
        catch (const winrt::hresult_error &error)
        {
            if (error.code() == HRESULT_FROM_WIN32(ERROR_FILE_EXISTS) ||
                error.code() == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS))
                title = job.options.text(L"VolumeExists");
            else if (error.code() == E_ACCESSDENIED || error.code() == HRESULT_FROM_WIN32(ERROR_WRITE_PROTECT))
                title = job.options.text(L"ChooseWritableFolder");
            else
                throw;
        }
    }
    throw winrt::hresult_canceled();
}
} // namespace protected_output
