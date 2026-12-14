// Ограничивает наследование дескрипторов тремя потоками ввода-вывода конкретного дочернего процесса.
#pragma once
#include <windows.h>
#include <algorithm>
#include <vector>

/// Запускает процесс с явно заданными каналами, чтобы параллельные декодеры не удерживали чужие каналы.
inline BOOL StartRedirected(const wchar_t *exe, wchar_t *command, DWORD flags, const wchar_t *cwd,
                            const STARTUPINFOW &streams, PROCESS_INFORMATION &child,
                            HANDLE *jobs = nullptr, size_t jobCount = 0)
{
    // Расширенный STARTUPINFO задаёт явный список наследуемых дескрипторов.
    STARTUPINFOEXW startup{};
    startup.StartupInfo = streams;
    startup.StartupInfo.cb = sizeof(startup);
    // Первый вызов получает требуемый размер списка атрибутов.
    SIZE_T size = 0;
    const DWORD attributes = jobCount ? 2 : 1;
    InitializeProcThreadAttributeList(nullptr, attributes, 0, &size);

    // Буфер владеет памятью списка атрибутов до завершения CreateProcessW.
    std::vector<BYTE> bytes(size);
    startup.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)bytes.data();
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, attributes, 0, &size))
        return FALSE;
    // Только используемые стандартные потоки разрешено наследовать.
    HANDLE handles[3]{};
    // Совпадающие стандартные потоки включаются в список один раз.
    size_t count = 0;
    for (auto h : {streams.hStdInput, streams.hStdOutput, streams.hStdError})
        if (std::find(handles, handles + count, h) == handles + count)
            handles[count++] = h;
    // Список должен быть готов до CreateProcess.
    BOOL ok = UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                                        sizeof(HANDLE) * count, nullptr, nullptr) &&
              (!jobCount || UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST,
                                                      jobs, sizeof(HANDLE) * jobCount, nullptr, nullptr)) &&
              CreateProcessW(exe, command, nullptr, nullptr, TRUE, flags | EXTENDED_STARTUPINFO_PRESENT, nullptr, cwd,
                             &startup.StartupInfo, &child);
    // Код ошибки сохраняется сразу после отказа, пока следующий вызов Win32 его не изменил.
    auto error = GetLastError();
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    if (!ok)
        SetLastError(error);
    return ok;
}
