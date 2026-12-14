// Интеграционная проверка центра через тот же интерфейс, что использует WinUI.
// Запускает две независимые операции создания или извлечения в уникальные тестовые каталоги,
// проверяет изоляцию команд, паузу, продолжение, отмену и выход процессов.
#include "../WinUIPrototype/Activity.h"
#include <iostream>
#include <winrt/base.h>

namespace
{
using namespace transfer;
struct TestTask
{
    DWORD pid{};
    winrt::handle process;
    fs::path output;
    std::wstring token;
    TestTask(const fs::path &exe, const fs::path &archive, const fs::path &dest, bool create) : output(dest)
    {
        fs::create_directories(output);
        auto cmd = L"\"" + exe.wstring() + (create ? L"\" create \"" : L"\" extract \"") + archive.wstring() +
                   L"\" \"" + (dest / L"output.zip").wstring() + L"\"";
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION info{};
        winrt::check_bool(
            CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &info));
        CloseHandle(info.hThread);
        process.attach(info.hProcess);
        pid = info.dwProcessId;
    }
    Snapshot Wait(State state)
    {
        for (int i = 0; i < 160; ++i)
        {
            for (auto &item : Activities())
                if (item.pid == pid && item.Active())
                {
                    token = item.id;
                    if (item.state == state && item.canPause && item.request == Request::None)
                        return item;
                }
            Sleep(50);
        }
        throw std::runtime_error("State timeout");
    }
    void Send(Request request)
    {
        if (!Control(token, request))
            throw std::runtime_error("Missing task");
    }
    void Cancel()
    {
        Send(Request::Cancel);
        if (WaitForSingleObject(process.get(), 15000) != WAIT_OBJECT_0 || !fs::is_empty(output))
            throw std::runtime_error("Cancel did not finish cleanly");
        for (auto &item : Activities())
            if (token == item.id && item.state == State::Cancelled)
                return;
        throw std::runtime_error("Missing cancellation record");
    }
    ~TestTask()
    {
        if (!token.empty())
            Control(token, Request::Cancel);
    }
};
} // namespace
int wmain(int argc, wchar_t **argv)
{
    const bool create = argc == 4 && std::wstring_view(argv[3]) == L"create";
    if (argc != 3 && !create)
        return 2;
    try
    {
        auto exe = fs::absolute(argv[1]), source = fs::absolute(argv[2]);
        if (!fs::is_regular_file(source) || !fs::is_regular_file(exe))
            return 2;
        auto base = source.parent_path() / (L"center-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                                            std::to_wstring(GetTickCount64()));
        TestTask a(exe, source, base / L"a", create);
        a.Wait(State::Running);
        a.Send(Request::Pause);
        a.Wait(State::Paused);
        TestTask b(exe, source, base / L"b", create);
        b.Wait(State::Running);
        if (a.token == b.token)
            throw std::runtime_error("Duplicate ID");
        if (Dismiss(a.token) || Dismiss(b.token))
            throw std::runtime_error("Active task dismissed");
        b.Cancel();
        a.Wait(State::Paused);
        a.Send(Request::Resume);
        a.Wait(State::Running);
        a.Send(Request::Pause);
        a.Wait(State::Paused);
        a.Cancel();
        if (!Dismiss(b.token) || Dismiss(b.token))
            throw std::runtime_error("Repeated dismissal");
        for (const auto &row : Activities())
            if (row.id == b.token)
                throw std::runtime_error("Dismissed task still visible");
        if (!Dismiss(a.token))
            throw std::runtime_error("Sibling history entry lost");
        fs::remove(base / L"a");
        fs::remove(base / L"b");
        fs::remove(base);
        std::cout
            << "Two jobs: pause, isolated cancel, resume, cancel while paused, individual dismissal, cleanup OK\n";
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
