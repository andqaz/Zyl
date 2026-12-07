// Запускает утилиты без консоли. Бинарные данные направляются в файл, пароль передаётся по каналу.
#include "../Progress/RedirectChild.h"
#include "Process.h"
#include <fstream>
#include <system_error>

static void Check(BOOL ok)
{
    if (!ok)
        throw std::system_error(GetLastError(), std::system_category());
}

fs::path Workspace(const fs::path &base)
{
    GUID id{};
    if (FAILED(CoCreateGuid(&id)))
        throw std::runtime_error("GUID");
    wchar_t name[40];
    StringFromGUID2(id, name, 40);
    auto path = base / (std::wstring(L".zyl-") + name);
    if (!fs::create_directory(path))
        throw std::runtime_error("Workspace");
    return path;
}

std::string ReadBytes(const fs::path &path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        throw std::runtime_error("Read");
    return {std::istreambuf_iterator<char>(stream), {}};
}

static std::wstring Quote(const std::wstring &s)
{
    std::wstring r = L"\"";
    size_t n = 0;
    for (auto c : s)
    {
        if (c == L'\\')
        {
            ++n;
            continue;
        }
        r.append(c == L'"' ? 2 * n + 1 : n, L'\\');
        n = 0;
        r += c;
    }
    return r + std::wstring(2 * n, L'\\') + L"\"";
}

void Command(const fs::path &exe, const std::vector<std::wstring> &args, const fs::path &cwd, const std::wstring &input,
             const fs::path &output)
{
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    Handle rd, wr;
    Check(CreatePipe(&rd.value, &wr.value, &sa, 0));
    Check(SetHandleInformation(wr.value, HANDLE_FLAG_INHERIT, 0));
    auto error = output;
    error += L".log";
    Handle out(CreateFileW(output.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, nullptr)),
        err(CreateFileW(error.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, nullptr));
    Check(out.value != INVALID_HANDLE_VALUE && err.value != INVALID_HANDLE_VALUE);
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = rd.value;
    si.hStdOutput = out.value;
    si.hStdError = err.value;
    std::wstring line = Quote(exe);
    for (auto &a : args)
        line += L" " + Quote(a);
    PROCESS_INFORMATION pi{};
    Check(StartRedirected(exe.c_str(), line.data(), CREATE_NO_WINDOW, cwd.c_str(), si, pi));
    Handle child(pi.hProcess), thread(pi.hThread);
    rd.reset();
    out.reset();
    err.reset();
    if (!input.empty())
    {
        auto bytes = Utf8(input) + "\n";
        DWORD written;
        WriteFile(wr.value, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
        SecureZeroMemory(bytes.data(), bytes.size());
    }
    wr.reset();
    // Длительное обновление solid-архива не должно блокировать отрисовку просмотрщика.
    while (MsgWaitForMultipleObjects(1, &child.value, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1)
    {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    DWORD code;
    Check(GetExitCodeProcess(child.value, &code));
    auto detail = ReadBytes(error);
    fs::remove(error);
    if (code)
        throw std::runtime_error(detail.empty() ? "Zyl (" + std::to_string(code) + ")" : detail);
}
