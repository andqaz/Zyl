// Изолирует системный запрос прав для последнего шага сохранения.
// Кодеки, обработка пароля и разбор архива остаются в обычном процессе.
#include "ProtectedOutput.h"
#include "../Desktop/Process.h"
#include <appmodel.h>
#include <future>
#include <shobjidl.h>
#include <winrt/base.h>
#include "WorkerApartment.h"

namespace protected_output
{
namespace
{
bool Denied(DWORD code)
{
    return code == ERROR_ACCESS_DENIED || code == ERROR_PRIVILEGE_NOT_HELD;
}

winrt::com_ptr<IShellItem> Item(const fs::path &path)
{
    winrt::com_ptr<IShellItem> item;
    winrt::check_hresult(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(item.put())));
    return item;
}

void CheckCancel(HANDLE cancel)
{
    if (WaitForSingleObject(cancel, 0) != WAIT_TIMEOUT)
        throw winrt::hresult_canceled();
}

void Transfer(const Moves &files, HWND owner, HANDLE cancel)
{
    auto shell = winrt::create_instance<IFileOperation>(CLSID_FileOperation);
    winrt::check_hresult(shell->SetOperationFlags(FOFX_SHOWELEVATIONPROMPT | FOF_NOERRORUI | FOFX_EARLYFAILURE |
                                                  FOF_NOCONFIRMMKDIR | FOFX_NOCOPYHOOKS));
    if (owner && IsWindowVisible(owner))
        winrt::check_hresult(shell->SetOwnerWindow(owner));
    for (const auto &[from, to] : files)
    {
        CheckCancel(cancel);
        if (!to.is_absolute() || to.filename().empty() || to.filename() == L".." || to.filename() == L".")
            throw std::invalid_argument("Invalid destination");
        auto src = Item(from);
        auto dest = Item(to.parent_path());
        winrt::check_hresult(shell->MoveItem(src.get(), dest.get(), to.filename().c_str(), nullptr));
    }
    CheckCancel(cancel);
    auto result = shell->PerformOperations();
    BOOL aborted = FALSE;
    winrt::check_hresult(shell->GetAnyOperationsAborted(&aborted));
    winrt::check_hresult(result);
    if (aborted)
        throw winrt::hresult_canceled();
    // Оболочка может считать пропуск по решению пользователя успешным
    // завершением.
    for (const auto &[from, to] : files)
        if (fs::exists(from) || !fs::exists(to))
            throw std::system_error(ERROR_WRITE_FAULT, std::system_category());
}
} // namespace

fs::path WorkspaceFor(const fs::path &parent, bool &fallback)
{
    fallback = false;
    try
    {
        return Workspace(parent);
    }
    catch (const fs::filesystem_error &e)
    {
        if (!Denied(e.code().value()))
            throw;
        fallback = true;
        return Workspace(fs::temp_directory_path());
    }
}

fs::path Publish(Operation &job, const Moves &files, const fs::path &requested, HWND owner, bool contents)
{
    if (files.empty())
        return requested;
    // Рабочие потоки WinUI используют MTA. Оболочке нужен отдельный STA.
    try
    {
        return std::async(std::launch::async, [&] {
            WorkerApartment apartment(winrt::apartment_type::single_threaded);
            CheckCancel(job.cancel.value);
            // TEMP может находиться на другом диске. При запрете создания
            // папок сам файл часто можно перенести без повышения прав.
            if (files.size() == 1)
            {
                const auto &[from, to] = files.front();
                if (fs::is_regular_file(from) && !fs::exists(to))
                {
                    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_COPY_ALLOWED))
                        return requested;
                    auto code = GetLastError();
                    if (!Denied(code))
                        throw std::system_error(code, std::system_category());
                }
            }
#ifdef ZYL_TEST_STORE_DESTINATION
            // Автономный тест того же диалога без регистрации тестового MSIX.
            return SaveElsewhere(job, files, requested, owner, contents);
#else
            UINT32 length = 0;
            if (GetCurrentPackageFullName(&length, nullptr) == ERROR_INSUFFICIENT_BUFFER)
            {
                // В обычной поставке Store нет allowElevation. Пробовать
                // повышение через COM здесь нельзя даже после согласия UAC.
                if (!fs::exists(job.options.home / L"Zyl.Publish.exe"))
                    return SaveElsewhere(job, files, requested, owner, contents);
                PublishPackage(job, files, owner);
            }
            else
                Transfer(files, owner, job.cancel.value);
            return requested;
#endif
        }).get();
    }
    catch (const winrt::hresult_error &error)
    {
        if (error.code() == HRESULT_FROM_WIN32(ERROR_CANCELLED) || error.code() == E_ABORT ||
            error.code() == COPYENGINE_E_USER_CANCELLED)
            SetEvent(job.cancel.value);
        throw std::runtime_error(Utf8(error.message().c_str()));
    }
}

fs::path Move(Operation &job, const fs::path &source, const fs::path &target, bool replace, bool fallback)
{
    if (!fallback)
    {
        if (MoveFileExW(source.c_str(), target.c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0))
            return target;
        DWORD code = GetLastError();
        if (!Denied(code))
            throw std::system_error(code, std::system_category());
    }
    if (!replace && fs::exists(target))
        throw std::system_error(ERROR_FILE_EXISTS, std::system_category());
    return Publish(job, {{source, target}}, target);
}
} // namespace protected_output
