// Передаёт байты выбранной записи прямо получателю перетаскивания; Job завершает декодер при отмене.
#include "EntryStream.h"
#include "../Progress/RedirectChild.h"
#include <array>
#include <winrt/base.h>
#include <wrl.h>
using namespace Microsoft::WRL;
class EntryStream final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IStream, FtmBase>
{
    // Пути декодера и архива сохраняются для отложенного чтения OLE.
    fs::path core, archive;
    // Размер и имя записи нужны до первого запроса на чтение.
    Entry entry;
    // Секрет сохраняется до запуска декодера этой записи.
    std::wstring password;
    // Необязательный владелец даёт потоку отмену текущей операции.
    const Operation *operation;
    // Задание, декодер и канал чтения принадлежат экземпляру IStream.
    Handle job, child, pipe;
    // Смещение измеряется в несжатых байтах данной записи.
    uint64_t position = 0;
    // Первый отказ сохраняется для последующих обращений IStream.
    HRESULT failure = S_OK;

    void Stop()
    {
        job.reset();
        child.reset();
        pipe.reset();
        position = 0;
    }

    void Start()
    {
        // Признак наследования определяет, какой конец канала может получить дочерний процесс.
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        // Концы каналов предназначены для данных записи и ввода пароля.
        Handle write, rd, wr;
        winrt::check_bool(CreatePipe(&pipe.value, &write.value, &sa, 0));
        winrt::check_bool(SetHandleInformation(pipe.value, HANDLE_FLAG_INHERIT, 0));
        winrt::check_bool(CreatePipe(&rd.value, &wr.value, &sa, 0));
        winrt::check_bool(SetHandleInformation(wr.value, HANDLE_FLAG_INHERIT, 0));
        // Диагностика не должна смешиваться с бинарным потоком файла.
        Handle sink(
            CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_READ, &sa, OPEN_EXISTING, 0, nullptr));
        // Перенаправление стандартных потоков задаётся до запуска дочернего процесса.
        STARTUPINFOW si{sizeof(si)};
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = rd.value;
        si.hStdOutput = write.value;
        si.hStdError = sink.value;
        job.value = CreateJobObjectW(nullptr, nullptr);
        winrt::check_bool(job.value != nullptr);
        // Завершение задания останавливает связанное дерево процессов.
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        winrt::check_bool(
            SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)));
        // Команда извлекает ровно одну запись в стандартный вывод.
        auto cp = std::to_wstring(entry.codePage);
        std::wstring command =
            L"\"" + core.wstring() + L"\" read -cp " + cp + L" -- \"" + archive.wstring() + L"\" \"" + entry.name + L"\"";
        if (operation)
            command = L"\"" + core.wstring() + L"\" x " + (entry.codePage ? L"-mcp=" + cp : L"") + L" -so -bso0 -bsp0 -spd -ssc \"-i!" + entry.name + L"\" -- \"" +
                      archive.wstring() + L"\"";
        // После успешного запуска вызывающий код получает два отдельных дескриптора: процесса и первичного потока.
        PROCESS_INFORMATION pi{};
        winrt::check_bool(StartRedirected(core.c_str(), command.data(), CREATE_NO_WINDOW | CREATE_SUSPENDED,
                                          core.parent_path().c_str(), si, pi));
        child.value = pi.hProcess;
        // Первичный поток возобновляется после настройки задания.
        Handle thread(pi.hThread);
        if ((operation && !AssignProcessToJobObject(operation->job.value, child.value)) ||
            !AssignProcessToJobObject(job.value, child.value))
        {
            TerminateProcess(child.value, 1);
            throw std::runtime_error("Job");
        }
        if (operation && WaitForSingleObject(operation->cancel.value, 0) == WAIT_OBJECT_0)
            throw std::runtime_error("Cancelled");
        winrt::check_bool(ResumeThread(thread.value) != DWORD(-1));
        rd.reset();
        write.reset();
        if (!password.empty())
        {
            // Буфер содержит байты, передаваемые в этом вызове ввода-вывода.
            auto bytes = Utf8(password) + "\n";
            // Фактическая длина операции заполняется вызываемым API.
            DWORD n;
            // Результат записи проверяется вместе с количеством переданных байтов.
            auto ok = WriteFile(wr.value, bytes.data(), (DWORD)bytes.size(), &n, nullptr);
            SecureZeroMemory(bytes.data(), bytes.size());
            winrt::check_bool(ok);
        }
    }

  public:
    EntryStream(fs::path c, fs::path a, Entry e, std::wstring p, const Operation *op)
        : core(std::move(c)), archive(std::move(a)), entry(std::move(e)), password(std::move(p)), operation(op)
    {
    }

    ~EntryStream()
    {
        Stop();
        SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
    }

    HRESULT STDMETHODCALLTYPE Read(void *dest, ULONG count, ULONG *actual) override
    {
        if (actual)
            *actual = 0;
        if (!dest && count)
            return STG_E_INVALIDPOINTER;
        if (FAILED(failure) || !count)
            return failure;
        try
        {
            if (!child.value)
                Start();
            // Сумма байтов, уже возвращаемых этим вызовом Read.
            ULONG got = 0;
            while (got < count && position < entry.size)
            {
                // Фактическая длина операции заполняется вызываемым API.
                DWORD n = 0;
                if (!ReadFile(pipe.value, (BYTE *)dest + got,
                              (DWORD)std::min<uint64_t>(count - got, entry.size - position), &n, nullptr) ||
                    !n)
                    throw std::runtime_error("Read");
                got += n;
                position += n;
            }
            if (position == entry.size)
            {
                // После ожидаемого размера проверяется отсутствие лишнего байта.
                BYTE extra;
                // Фактическая длина операции заполняется вызываемым API.
                DWORD n, code;
                if (ReadFile(pipe.value, &extra, 1, &n, nullptr) && n)
                    throw std::runtime_error("Size");
                WaitForSingleObject(child.value, INFINITE);
                if (!GetExitCodeProcess(child.value, &code) || code)
                    throw std::runtime_error("Decode");
            }
            if (actual)
                *actual = got;
            return got == count ? S_OK : S_FALSE;
        }
        catch (...)
        {
            Stop();
            return failure = STG_E_READFAULT;
        }
    }

    HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER delta, DWORD origin, ULARGE_INTEGER *pos) override
    {
        // Точка отсчёта зависит от режима STREAM_SEEK.
        uint64_t base = origin == STREAM_SEEK_SET ? 0 : origin == STREAM_SEEK_CUR ? position : entry.size;
        if (origin > STREAM_SEEK_END || (delta.QuadPart < 0 && uint64_t(-(delta.QuadPart + 1)) + 1 > base))
            return STG_E_INVALIDFUNCTION;
        // Желаемое смещение отсчитывается от выбранной базы.
        auto target = base + delta.QuadPart;
        if (target > entry.size)
            return STG_E_INVALIDFUNCTION;
        if (target < position)
            Stop();
        // Пропускаемые байты декодируются небольшими порциями.
        std::array<BYTE, 32768> buffer;
        while (position < target)
        {
            // Фактическая длина операции заполняется вызываемым API.
            ULONG n;
            // Код чтения сообщает и ошибку, и достижение конца записи.
            auto hr = Read(buffer.data(), (ULONG)std::min<uint64_t>(target - position, buffer.size()), &n);
            if (FAILED(hr))
                return hr;
        }
        if (pos)
            pos->QuadPart = position;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE CopyTo(IStream *out, ULARGE_INTEGER count, ULARGE_INTEGER *rd,
                                     ULARGE_INTEGER *wr) override
    {
        if (!out)
            return E_POINTER;
        // Сумма переданных байтов ограничивает оставшийся объём CopyTo.
        uint64_t total = 0;
        if (rd)
            rd->QuadPart = 0;
        if (wr)
            wr->QuadPart = 0;
        // Буфер содержит байты, передаваемые в этом вызове ввода-вывода.
        std::array<BYTE, 65536> bytes;
        while (total < count.QuadPart)
        {
            // Фактическая длина операции заполняется вызываемым API.
            ULONG n = 0, m = 0;
            // Код чтения сообщает и ошибку, и достижение конца записи.
            auto hr = Read(bytes.data(), (ULONG)std::min<uint64_t>(bytes.size(), count.QuadPart - total), &n);
            if (FAILED(hr))
                return hr;
            if (rd)
                rd->QuadPart += n;
            if (n)
            {
                hr = out->Write(bytes.data(), n, &m);
                if (wr)
                    wr->QuadPart += m;
                if (FAILED(hr) || m != n)
                    return STG_E_WRITEFAULT;
            }
            total += n;
            if (!n)
                return S_FALSE;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Stat(STATSTG *info, DWORD) override
    {
        if (!info)
            return E_POINTER;
        *info = {};
        info->type = STGTY_STREAM;
        info->cbSize.QuadPart = entry.size;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Write(const void *, ULONG, ULONG *) override
    {
        return STG_E_ACCESSDENIED;
    }

    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override
    {
        return STG_E_ACCESSDENIED;
    }

    HRESULT STDMETHODCALLTYPE Commit(DWORD) override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Revert() override
    {
        return STG_E_INVALIDFUNCTION;
    }

    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override
    {
        return STG_E_INVALIDFUNCTION;
    }

    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override
    {
        return STG_E_INVALIDFUNCTION;
    }

    HRESULT STDMETHODCALLTYPE Clone(IStream **) override
    {
        return E_NOTIMPL;
    }
};

HRESULT CreateEntryStream(const fs::path &core, const fs::path &archive, const Entry &entry,
                          const std::wstring &password, IStream **result, const Operation *operation)
{
    // Объект COM удерживает состояние записи после возврата из функции.
    auto stream = Make<EntryStream>(core, archive, entry, password, operation);
    return stream.CopyTo(result);
}
