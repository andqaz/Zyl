// Ограничивает наследование дескрипторов тремя потоками ввода-вывода конкретного дочернего процесса.
#pragma once
#include <windows.h>
#include <algorithm>
#include <vector>

/// Запускает процесс с явно заданными каналами, чтобы параллельные декодеры не удерживали чужие каналы.
inline BOOL StartRedirected(const wchar_t *exe, wchar_t *command, DWORD flags, const wchar_t *cwd,
                            const STARTUPINFOW &streams, PROCESS_INFORMATION &child)
{
    STARTUPINFOEXW startup{};
    startup.StartupInfo = streams;
    startup.StartupInfo.cb = sizeof(startup);
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);

    std::vector<BYTE> bytes(size);
    startup.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)bytes.data();
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size))
        return FALSE;
    HANDLE handles[3]{};
    size_t count = 0;
    for (auto h : {streams.hStdInput, streams.hStdOutput, streams.hStdError})
        if (std::find(handles, handles + count, h) == handles + count)
            handles[count++] = h;
    BOOL ok = UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                                        sizeof(HANDLE) * count, nullptr, nullptr) &&
              CreateProcessW(exe, command, nullptr, nullptr, TRUE, flags | EXTENDED_STARTUPINFO_PRESENT, nullptr, cwd,
                             &startup.StartupInfo, &child);
    auto error = GetLastError();
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    if (!ok)
        SetLastError(error);
    return ok;
}
