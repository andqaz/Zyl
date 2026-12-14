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
    // Системный идентификатор даёт операции отдельное имя, в том числе при одновременном запуске.
    GUID id{};
    if (FAILED(CoCreateGuid(&id)))
        throw std::runtime_error("GUID");
    // Текстовый GUID отличает каталоги одновременно работающих задач.
    wchar_t name[40];
    StringFromGUID2(id, name, 40);
    // Рабочий каталог создаётся под выбранной базой.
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
    // Буфер экранированного аргумента для CreateProcessW.
    std::wstring r = L"\"";
    // Накопленные обратные слеши обрабатываются особо перед кавычкой.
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

// Указанный в каталоге размер может быть ложным. Ограничиваем фактический
// поток декодера до записи на диск, в том числе для внешних кодеков.
static void CopyLimited(HANDLE pipe, HANDLE file, uint64_t remaining)
{
    char buffer[65536];
    for (;;) {
        DWORD count = 0;
        if (!ReadFile(pipe, buffer, sizeof(buffer), &count, nullptr)) {
            const auto code = GetLastError();
            if (code == ERROR_BROKEN_PIPE) return;
            throw std::system_error(code, std::system_category());
        }
        if (!count) return;
        if (count > remaining) throw std::length_error("Preview limit");
        DWORD written = 0;
        Check(WriteFile(file, buffer, count, &written, nullptr));
        if (written != count) throw std::runtime_error("Incomplete write");
        remaining -= count;
    }
}

void Command(const fs::path &exe, const std::vector<std::wstring> &args, const fs::path &cwd, const std::wstring &input,
             const fs::path &output, HANDLE ownerJob, uint64_t limit, std::stop_token stop)
{
    // Признак наследования определяет, какой конец канала может получить дочерний процесс.
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    // Родитель пишет во входной канал дочернего процесса.
    Handle rd, wr;
    Check(CreatePipe(&rd.value, &wr.value, &sa, 0));
    Check(SetHandleInformation(wr.value, HANDLE_FLAG_INHERIT, 0));
    // Диагностика хранится отдельно от полезного вывода команды.
    auto error = output;
    error += L".log";
    // Дескрипторы разделяют поток данных и сообщения кодировщика.
    Handle out(CreateFileW(output.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, nullptr)),
        err(CreateFileW(error.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, nullptr));
    Check(out.value != INVALID_HANDLE_VALUE && err.value != INVALID_HANDLE_VALUE);
    // Перенаправление стандартных потоков задаётся до запуска дочернего процесса.
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = rd.value;
    Handle source, sink;
    if (limit != UINT64_MAX) {
        Check(CreatePipe(&source.value, &sink.value, &sa, 0));
        Check(SetHandleInformation(source.value, HANDLE_FLAG_INHERIT, 0));
        Check(SetHandleInformation(out.value, HANDLE_FLAG_INHERIT, 0));
    }
    si.hStdOutput = sink.value ? sink.value : out.value;
    si.hStdError = err.value;
    // Первый аргумент содержит полный путь к программе. Пробелы в нём должны пережить разбор командной строки Windows.
    std::wstring line = Quote(exe);
    for (auto &a : args)
        line += L" " + Quote(a);
    // После успешного запуска вызывающий код получает два отдельных дескриптора: процесса и первичного потока.
    PROCESS_INFORMATION pi{};
    Handle job(CreateJobObjectW(nullptr, nullptr));
    Check(job.value != nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    Check(SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)));
    HANDLE jobs[] = {ownerJob ? ownerJob : job.value, job.value};
    Check(StartRedirected(exe.c_str(), line.data(), CREATE_NO_WINDOW, cwd.c_str(), si, pi, jobs, ownerJob ? 2 : 1));
    // Процесс и первичный поток закрываются независимо после запуска.
    Handle child(pi.hProcess), thread(pi.hThread);
    // После запуска декодер уже принадлежит заданию. Если окно закрыли раньше,
    // stop_callback срабатывает сразу и не оставляет процесс ждать ввода.
    std::stop_callback cancel(stop, [&job] {
        if (!TerminateJobObject(job.value, ERROR_CANCELLED))
            OutputDebugStringW(L"Zyl: failed to cancel decoder");
    });
    rd.reset();
    sink.reset();
    if (!source.value) out.reset();
    err.reset();
    if (!input.empty())
    {
        // Пароль передаётся в кодировке UTF-8 по каналу.
        auto bytes = Utf8(input) + "\n";
        // Фактическая длина записи позволяет заметить обрыв канала.
        DWORD written;
        WriteFile(wr.value, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
        SecureZeroMemory(bytes.data(), bytes.size());
    }
    wr.reset();
    std::future<void> copying;
    if (source.value) {
        copying = std::async(std::launch::async, [&] {
            try {
                CopyLimited(source.value, out.value, limit);
            } catch (...) {
                TerminateJobObject(job.value, ERROR_CANCELLED);
                throw;
            }
        });
    }
    // Длительное обновление solid-архива не должно блокировать отрисовку просмотрщика.
    while (MsgWaitForMultipleObjects(1, &child.value, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1)
    {
        // Пока идёт работа, главное окно продолжает получать сообщения.
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT) {
                TerminateJobObject(job.value, ERROR_CANCELLED);
                PostQuitMessage(static_cast<int>(msg.wParam));
                throw std::runtime_error("Window closed");
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (copying.valid()) {
        copying.get();
    }
    // Нулевой выход означает, что дочерняя команда завершилась успешно.
    DWORD code;
    Check(GetExitCodeProcess(child.value, &code));
    // Декодированный текст ошибки понадобится пользовательскому сообщению.
    auto detail = ReadBytes(error);
    fs::remove(error);
    if (code)
        throw std::runtime_error(detail.empty() ? "Zyl (" + std::to_string(code) + ")" : detail);
}
