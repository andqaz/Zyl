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

namespace {
// ReadFile может ждать декодер без вывода, в том числе при остановке на паузе.
// Ждём сигнал отмены независимо от потока чтения и только для задания операции.
class CoreCancellation
{
    PTP_WAIT wait = nullptr;
    static void CALLBACK Cancel(PTP_CALLBACK_INSTANCE, void *job, PTP_WAIT, TP_WAIT_RESULT) noexcept
    {
        if (!TerminateJobObject(job, ERROR_CANCELLED))
            OutputDebugStringW(L"Zyl: cannot cancel core job");
    }

  public:
    // Владельцы задания и события живут до выхода из RunCore.
    CoreCancellation(HANDLE job, HANDLE cancel)
    {
        wait = CreateThreadpoolWait(Cancel, job, nullptr);
        Check(wait != nullptr);
        SetThreadpoolWait(wait, cancel, nullptr);
    }
    CoreCancellation(const CoreCancellation &) = delete;
    CoreCancellation &operator=(const CoreCancellation &) = delete;
    ~CoreCancellation()
    {
        SetThreadpoolWait(wait, nullptr, nullptr);
        WaitForThreadpoolWaitCallbacks(wait, TRUE);
        CloseThreadpoolWait(wait);
    }
};
} // namespace

static std::wstring Quote(const std::wstring &value)
{
    // Командная строка Windows должна сохранить кавычки внутри аргумента.
    std::wstring result = L"\"";
    // Перед кавычкой и концом аргумента обратные слеши экранируются иначе.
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

static void Consume(HWND ui, const std::string &line, std::string &diagnostics, int &previous, ProgressRange range)
{
    // Представление строки позволяет разобрать процент без дополнительной копии.
    std::string_view s = line;
    // 7-Zip может выравнивать процент пробелами слева.
    auto start = s.find_first_not_of(" \t");
    if (start == s.npos)
        return;
    s.remove_prefix(start);
    // Ядро пишет PROGRESS, внешний кодировщик использует знак процента.
    bool protocol = s.starts_with("PROGRESS ");
    if (protocol)
        s.remove_prefix(9);
    // За пределами 0–100 число считается диагностикой, а не прогрессом.
    int value = 0;
    // Конец разобранного числа нужен для проверки суффикса, err сообщает о переполнении.
    auto [end, err] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (err == std::errc{} && (protocol || (end < s.data() + s.size() && *end == '%')) && value >= 0 && value <= 100)
    {
        value = range.start + value * (range.end - range.start) / 100;
        if (previous != value)
            PostMessageW(ui, WM_ZYL_PROGRESS, value, 0);
        previous = value;
        return;
    }
    diagnostics.append(line + "\n");
    if (diagnostics.size() > 8192)
        diagnostics.erase(0, diagnostics.size() - 8192);
}

ChildResult RunCore(HWND ui, HANDLE job, HANDLE cancel, const fs::path &exe, const std::vector<std::wstring> &args,
                    const std::wstring &password, const fs::path &cwd,
                    const std::function<void(const std::string &)> &observe, ProgressRange range)
{
    // Признак наследования определяет, какой конец канала может получить дочерний процесс.
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    // read и write образуют канал вывода, input и send передают ввод дочернему процессу.
    Handle read, write, input, send;
    Check(CreatePipe(&read.value, &write.value, &security, 0));
    Check(SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0));
    Check(CreatePipe(&input.value, &send.value, &security, 0));
    Check(SetHandleInformation(send.value, HANDLE_FLAG_INHERIT, 0));
    // Перенаправление стандартных потоков задаётся до запуска дочернего процесса.
    STARTUPINFOW start{sizeof(start)};
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdInput = input.value;
    start.hStdOutput = write.value;
    start.hStdError = write.value;
    // Первый аргумент содержит полный путь к программе. Пробелы в нём должны пережить разбор командной строки Windows.
    std::wstring line = Quote(exe.wstring());
    for (const auto &arg : args)
        line += L" " + Quote(arg);
    // После успешного запуска вызывающий код получает два отдельных дескриптора: процесса и первичного потока.
    CoreCancellation cancellation(job, cancel);
    PROCESS_INFORMATION info{};
    Check(StartRedirected(exe.c_str(), line.data(), CREATE_SUSPENDED | CREATE_NO_WINDOW,
                          cwd.empty() ? exe.parent_path().c_str() : cwd.c_str(), start, info, &job, 1));
    // Оба дескриптора принадлежат родителю после CreateProcess.
    Handle child(info.hProcess), thread(info.hThread);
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
        // Пароль уходит через стандартный ввод в UTF-8, завершающий перевод строки подтверждает ввод.
        auto bytes = Utf8(password) + "\n";
        // Сверяем фактическую запись с длиной подготовленного ввода.
        DWORD count;
        // После записи буфер пароля очищается независимо от результата.
        BOOL ok = WriteFile(send.value, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr);
        SecureZeroMemory(bytes.data(), bytes.size());
        if (!ok && GetLastError() != ERROR_BROKEN_PIPE)
            Check(FALSE);
    }
    send.reset();
    // Незавершённая строка переживает чтение следующего блока, diagnostics хранит последние сообщения.
    std::string current, diagnostics;
    int previous = -1;
    const bool details = args.size() > 1 && args[1] == L"-progress-files";
    auto consumeLine = [&] {
        if (observe)
            observe(current);
        if (details && (current.starts_with("CURRENT ") || current.starts_with("+ ") || current.starts_with("- ")))
            return;
        Consume(ui, current, diagnostics, previous, range);
    };
    // Граница блока чтения может разрезать строку прогресса.
    char buffer[4096];
    // Цикл разбирает только фактически прочитанные байты.
    DWORD size;
    while (ReadFile(read.value, buffer, sizeof(buffer), &size, nullptr) && size)
    {
        // Смещение байта в текущей порции вывода.
        for (DWORD i = 0; i < size; ++i)
        {
            // Переводы строки и возврат каретки могут разделять отчёты кодировщика.
            char c = buffer[i];
            if (c == '\n' || c == '\r')
            {
                if (!current.empty())
                {
                    consumeLine();
                }
                current.clear();
            }
            else if (current.size() < 262144)
                current += c;
        }
    }
    if (!current.empty())
    {
        consumeLine();
    }
    WaitForSingleObject(child.value, INFINITE);
    // Код завершения возвращается отдельно от текста диагностики.
    DWORD code;
    Check(GetExitCodeProcess(child.value, &code));
    return {code, diagnostics};
}
