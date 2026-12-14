// Завершает процессы установленной копии Zyl перед удалением файлов.
// Деинсталлятор вызывает этот код после подтверждения удаления. Путь образа
// проверяется по дескриптору самого процесса, включая повторную проверку перед остановкой.
#include "Process.h"
#include <tlhelp32.h>
#include <algorithm>
#include <system_error>

namespace {
bool IsBundledName(const wchar_t *name)
{
    for (auto binary : {L"Zyl.Desktop.exe", L"Zyl.Progress.exe", L"zyl.exe", L"zyl-7zr.exe", L"7z.exe"})
        if (!_wcsicmp(name, binary)) return true;
    return false;
}

bool IsInstalledProcess(HANDLE process, const fs::path &directory)
{
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &size)) return false;
    path.resize(size);
    const fs::path image(path);
    std::error_code error;
    return IsBundledName(image.filename().c_str()) && fs::equivalent(image.parent_path(), directory, error);
}

BOOL CALLBACK CloseWindowOfProcess(HWND window, LPARAM pid)
{
    DWORD owner{};
    GetWindowThreadProcessId(window, &owner);
    if (owner == static_cast<DWORD>(pid) && IsWindowVisible(window))
        PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}
}

void StopInstalledProcesses(const fs::path &directory)
{
    const auto start = GetTickCount64();
    constexpr ULONGLONG gracePeriod = 3000, timeout = 12000;
    std::vector<DWORD> notified;
    for (;;) {
        Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        PROCESSENTRY32W entry{sizeof(entry)};
        if (snapshot.value == INVALID_HANDLE_VALUE || !Process32FirstW(snapshot.value, &entry))
            throw std::system_error(GetLastError(), std::system_category());
        bool found = false;
        do {
            auto pid = entry.th32ProcessID;
            if (pid == GetCurrentProcessId() || !IsBundledName(entry.szExeFile)) continue;
            Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
            if (!process.value || !IsInstalledProcess(process.value, directory) ||
                WaitForSingleObject(process.value, 0) == WAIT_OBJECT_0) continue;
            found = true;
            if (GetTickCount64() - start < gracePeriod) {
                if (std::find(notified.begin(), notified.end(), pid) == notified.end()) {
                    EnumWindows(CloseWindowOfProcess, pid);
                    notified.push_back(pid);
                }
                continue;
            }
            Handle target(OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
            if (!target.value || (IsInstalledProcess(target.value, directory) &&
                                  !TerminateProcess(target.value, ERROR_CANCELLED))) {
                auto error = GetLastError();
                if (WaitForSingleObject(process.value, 0) != WAIT_OBJECT_0)
                    throw std::system_error(error, std::system_category());
            }
        } while (Process32NextW(snapshot.value, &entry));
        if (GetLastError() != ERROR_NO_MORE_FILES)
            throw std::system_error(GetLastError(), std::system_category());
        if (!found) return;
        if (GetTickCount64() - start >= timeout)
            throw std::system_error(ERROR_TIMEOUT, std::system_category());
        Sleep(75);
    }
}
