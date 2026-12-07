// Запускает ядро приостановленным, присоединяет к Job до исполнения и читает его реальный прогресс через канал.
#include "RedirectChild.h"
#include "Worker.h"
#include "resource.h"
#include <charconv>
#include <system_error>

static void Check(BOOL ok)
{
    if (!ok)
        throw std::system_error(GetLastError(), std::system_category());
}

static std::wstring Quote(const std::wstring &value)
{
    std::wstring result = L"\"";
    size_t slashes = 0;
    for (auto c : value)
    {
        if (c == L'\\')
        {
            ++slashes;
            continue;
        }
        result.append(c == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        slashes = 0;
        result += c;
    }
    result.append(2 * slashes, L'\\');
    return result + L'"';
}

static void Consume(HWND ui, const std::string &line, std::string &diagnostics)
{
    std::string_view s = line;
    auto start = s.find_first_not_of(" \t");
    if (start == s.npos)
        return;
    s.remove_prefix(start);
    bool protocol = s.starts_with("PROGRESS ");
    if (protocol)
        s.remove_prefix(9);
    int value = 0;
    auto [end, err] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (err == std::errc{} && (protocol || (end < s.data() + s.size() && *end == '%')) && value >= 0 && value <= 100)
    {
        PostMessageW(ui, WM_ZYL_PROGRESS, value, 0);
        return;
    }
    diagnostics.append(line + "\n");
    if (diagnostics.size() > 8192)
        diagnostics.erase(0, diagnostics.size() - 8192);
}

ChildResult RunCore(HWND ui, HANDLE job, HANDLE cancel, const fs::path &exe, const std::vector<std::wstring> &args,
                    const std::wstring &password, const fs::path &cwd,
                    const std::function<void(const std::string &)> &observe)
{
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    Handle read, write, input, send;
    Check(CreatePipe(&read.value, &write.value, &security, 0));
    Check(SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0));
    Check(CreatePipe(&input.value, &send.value, &security, 0));
    Check(SetHandleInformation(send.value, HANDLE_FLAG_INHERIT, 0));
    STARTUPINFOW start{sizeof(start)};
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdInput = input.value;
    start.hStdOutput = write.value;
    start.hStdError = write.value;
    std::wstring line = Quote(exe.wstring());
    for (const auto &arg : args)
        line += L" " + Quote(arg);
    PROCESS_INFORMATION info{};
    Check(StartRedirected(exe.c_str(), line.data(), CREATE_SUSPENDED | CREATE_NO_WINDOW,
                          cwd.empty() ? exe.parent_path().c_str() : cwd.c_str(), start, info));
    Handle child(info.hProcess), thread(info.hThread);
    if (!AssignProcessToJobObject(job, child.value))
    {
        auto error = GetLastError();
        TerminateProcess(child.value, 1);
        throw std::system_error(error, std::system_category());
    }
    if (WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0)
    {
        TerminateJobObject(job, ERROR_CANCELLED);
        return {ERROR_CANCELLED, {}};
    }
    if (ResumeThread(thread.value) == DWORD(-1))
    {
        TerminateJobObject(job, 1);
        throw std::runtime_error("ResumeThread");
    }
    write.reset();
    input.reset();
    if (!password.empty())
    {
        auto bytes = Utf8(password) + "\n";
        DWORD count;
        BOOL ok = WriteFile(send.value, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr);
        SecureZeroMemory(bytes.data(), bytes.size());
        if (!ok && GetLastError() != ERROR_BROKEN_PIPE)
            Check(FALSE);
    }
    send.reset();
    std::string current, diagnostics;
    char buffer[4096];
    DWORD size;
    while (ReadFile(read.value, buffer, sizeof(buffer), &size, nullptr) && size)
    {
        for (DWORD i = 0; i < size; ++i)
        {
            char c = buffer[i];
            if (c == '\n' || c == '\r')
            {
                if (!current.empty())
                {
                    if (observe)
                        observe(current);
                    Consume(ui, current, diagnostics);
                }
                current.clear();
            }
            else if (current.size() < 262144)
                current += c;
        }
    }
    if (!current.empty())
    {
        if (observe)
            observe(current);
        Consume(ui, current, diagnostics);
    }
    WaitForSingleObject(child.value, INFINITE);
    DWORD code;
    Check(GetExitCodeProcess(child.value, &code));
    return {code, diagnostics};
}
