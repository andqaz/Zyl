// Публикация результатов MSIX через отдельный процесс с явным согласием UAC.
// В командной строке только идентификатор процесса и дескрипторы. Список путей
// живёт в памяти до завершения помощника, архив и пароль ему не передаются.
#include "ProtectedOutput.h"
#include <shellapi.h>
#include <winrt/base.h>

namespace protected_output
{
void PublishPackage(Operation &job, const Moves &files, HWND owner)
{
    std::wstring plan;
    for (const auto &[from, to] : files)
    {
        for (auto path : {&from, &to})
        {
            plan.append(path->native());
            plan.push_back(0);
        }
    }
    if (plan.size() > MaxPlanChars)
        throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW));
    DWORD bytes = DWORD(plan.size() * sizeof(wchar_t));
    Handle mapping(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, bytes, nullptr));
    winrt::check_bool(mapping.value != nullptr);
    void *view = MapViewOfFile(mapping.value, FILE_MAP_WRITE, 0, 0, bytes);
    winrt::check_bool(view != nullptr);
    memcpy(view, plan.data(), bytes);
    UnmapViewOfFile(view);

    auto exe = job.options.home / L"Zyl.Publish.exe";
    auto args = std::to_wstring(GetCurrentProcessId()) + L" " + std::to_wstring(HandleToULong(mapping.value)) +
                L" " + std::to_wstring(plan.size()) + L" " + std::to_wstring(HandleToULong(job.cancel.value));
    SHELLEXECUTEINFOW launch{sizeof(launch)};
    launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    launch.hwnd = owner;
    launch.lpVerb = L"runas";
    launch.lpFile = exe.c_str();
    launch.lpParameters = args.c_str();
    launch.nShow = SW_HIDE;
    winrt::check_bool(ShellExecuteExW(&launch));
    Handle child(launch.hProcess);
    winrt::check_bool(child.value != nullptr);
    winrt::check_bool(WaitForSingleObject(child.value, INFINITE) == WAIT_OBJECT_0);
    DWORD code;
    winrt::check_bool(GetExitCodeProcess(child.value, &code));
    if (code) throw winrt::hresult_error(HRESULT_FROM_WIN32(code));
    for (const auto &[from, to] : files)
        if (!fs::exists(to)) throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_WRITE_FAULT));
}
} // namespace protected_output
