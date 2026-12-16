// Проверка отмены через тот же Command и stop_token, что использует WinUI.
// Вызывающая сторона передаёт ядро, ZIP, папку, план, выбор и пустую рабочую
// папку прогона. Запись прерывается после появления первых сжатых данных.
#include "../Desktop/Process.h"
#include <chrono>
#include <iostream>
#include <thread>

/// Возвращает 0 только после отмены дочернего процесса без публикации ZIP.
int wmain(int argc, wchar_t **argv)
{
    if (argc != 7)
        return 2;
    auto dir = fs::absolute(argv[6]);
    if (!fs::is_directory(dir) || !fs::is_empty(dir))
        return 3;
    const auto candidate = dir / L"updated.zip";
    bool cancelled = false;
    std::atomic<bool> done{};
    std::jthread work([&](std::stop_token stop) {
        try
        {
            Command(fs::absolute(argv[1]), {L"update-zip", fs::absolute(argv[2]).wstring(),
                        fs::absolute(argv[3]).wstring(), fs::absolute(argv[4]).wstring(),
                        fs::absolute(argv[5]).wstring(), candidate.wstring()},
                    dir, L"", dir / L"result", nullptr, UINT64_MAX, stop);
        }
        catch (const std::exception &e)
        {
            cancelled = stop.stop_requested() && std::string(e.what()) == "Zyl (" + std::to_string(ERROR_CANCELLED) + ")";
            std::cout << e.what() << '\n';
        }
        done = true;
    });
    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!done && std::chrono::steady_clock::now() < until)
    {
        for (const auto &file : fs::directory_iterator(dir))
        {
            std::error_code error;
            auto size = file.file_size(error);
            if (error || size < (1u << 20) || !file.path().filename().wstring().starts_with(L".zyl-"))
                continue;
            std::cout << "Written: " << size << '\n';
            work.request_stop();
            work.join();
            return cancelled && !fs::exists(candidate) ? 0 : 1;
        }
        Sleep(10);
    }
    return 4;
}
