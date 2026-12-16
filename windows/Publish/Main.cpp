// Точка входа помощника MSIX. Принимает план только из процесса Zyl.Desktop
// этой же установки, проверяет границы буфера и возвращает код ошибки Win32.
// Не загружает WinUI, плагины, скрипты или архивные кодеки.
#include "Output.h"
#include <appmodel.h>
#include <shellapi.h>

namespace
{
DWORD Number(const wchar_t *text)
{
    wchar_t *end = nullptr;
    auto value = wcstoull(text, &end, 10);
    if (!value || *end || value > MAXDWORD) throw winrt::hresult_invalid_argument();
    return DWORD(value);
}

void CheckClient(HANDLE process)
{
    wchar_t caller[PACKAGE_FULL_NAME_MAX_LENGTH], local[PACKAGE_FULL_NAME_MAX_LENGTH];
    UINT32 a = ARRAYSIZE(caller), b = ARRAYSIZE(local);
    if (GetPackageFullName(process, &a, caller) || GetCurrentPackageFullName(&b, local) || wcscmp(caller, local))
        throw winrt::hresult_access_denied();
    std::wstring path(32768, 0), self(32768, 0);
    DWORD size = DWORD(path.size());
    winrt::check_bool(QueryFullProcessImageNameW(process, 0, path.data(), &size));
    path.resize(size);
    self.resize(GetModuleFileNameW(nullptr, self.data(), DWORD(self.size())));
    if (self.empty() || fs::path(self).parent_path() / L"Zyl.Desktop.exe" != fs::path(path))
        throw winrt::hresult_access_denied();
}

protected_output::Moves ReadPlan(HANDLE mapping, DWORD length)
{
    if (length > protected_output::MaxPlanChars) throw winrt::hresult_invalid_argument();
    auto view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, length * sizeof(wchar_t));
    winrt::check_pointer(view);
    std::wstring plan(static_cast<const wchar_t *>(view), length);
    UnmapViewOfFile(view);
    protected_output::Moves files;
    size_t start = 0;
    while (start < plan.size())
    {
        auto mid = plan.find(L'\0', start);
        if (mid == start || mid == plan.npos) throw winrt::hresult_invalid_argument();
        auto end = plan.find(L'\0', mid + 1);
        if (end == mid + 1 || end == plan.npos) throw winrt::hresult_invalid_argument();
        files.emplace_back(plan.substr(start, mid - start), plan.substr(mid + 1, end - mid - 1));
        start = end + 1;
    }
    return files;
}
} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    try
    {
        int count = 0;
        auto args = CommandLineToArgvW(GetCommandLineW(), &count);
        if (!args || count != 5) return ERROR_INVALID_PARAMETER;
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_DUP_HANDLE, FALSE, Number(args[1])));
        winrt::check_bool(process.value != nullptr);
        CheckClient(process.value);
        Handle mapping, cancel, token;
        winrt::check_bool(DuplicateHandle(process.value, ULongToHandle(Number(args[2])), GetCurrentProcess(),
                                          &mapping.value, FILE_MAP_READ, FALSE, 0));
        winrt::check_bool(DuplicateHandle(process.value, ULongToHandle(Number(args[4])), GetCurrentProcess(),
                                          &cancel.value, SYNCHRONIZE, FALSE, 0));
        winrt::check_bool(OpenProcessToken(process.value, TOKEN_QUERY | TOKEN_DUPLICATE, &token.value));
        auto files = ReadPlan(mapping.value, Number(args[3]));
        LocalFree(args);
        protected_output::Output(token.value, cancel.value).Run(files);
        return 0;
    }
    catch (const std::system_error &error) { return error.code().value(); }
    catch (...) { return winrt::to_hresult(); }
}
