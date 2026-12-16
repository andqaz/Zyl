// Общий журнал текущего пользователя. Windows освобождает мьютекс и отображение
// при завершении процесса. Проверка времени создания отличает повторно выданные PID.
#include "Activity.h"
#include "../../shared/formats.h"
#include "OperationHistory.h"
#include "RetryPlan.h"
#include <algorithm>
#include <shlobj.h>
#include <winrt/base.h>

namespace transfer
{
namespace
{
struct Journal
{
    uint64_t window;
    wchar_t focus[37];
    Snapshot entries[256];
};
struct Storage
{
    winrt::handle mutex, file, mapping;
    Journal *journal{};
    Storage()
    {
        mutex.attach(CreateMutexW(nullptr, FALSE, L"Local\\Zyl.Operations.v1"));
#ifdef ZYL_TEST_ASYNC_TRANSFERS
        // Нагрузочный прогон не должен вытеснять операции пользователя из журнала.
        wchar_t testPath[32768]{};
        auto length = GetEnvironmentVariableW(L"ZYL_ASYNC_TEST", testPath, ARRAYSIZE(testPath));
        if (!length || length >= ARRAYSIZE(testPath))
            return;
        auto folder = fs::path(testPath) / L"Activity";
#else
        PWSTR local{};
        if (!mutex || FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
            return;
        auto folder = fs::path(local) / L"Zyl";
        CoTaskMemFree(local);
#endif
        std::error_code ec;
        fs::create_directories(folder, ec);
        if (ec)
            return;
        DWORD session{};
        if (!ProcessIdToSessionId(GetCurrentProcessId(), &session))
            return;
        auto name = folder / (L"operations-v1-" + std::to_wstring(session) + L".bin");
        HANDLE raw = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (raw == INVALID_HANDLE_VALUE)
            return;
        file.attach(raw);
        mapping.attach(CreateFileMappingW(raw, nullptr, PAGE_READWRITE, 0, sizeof(Journal), nullptr));
        if (mapping)
            journal = static_cast<Journal *>(MapViewOfFile(mapping.get(), FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Journal)));
    }
    ~Storage()
    {
        if (journal)
            UnmapViewOfFile(journal);
    }
};
struct Access
{
    Journal *j{};
    HANDLE mutex{};
    Access()
    {
        static Storage storage;
        if (!storage.journal)
            return;
        mutex = storage.mutex.get();
        DWORD rc = WaitForSingleObject(mutex, 150);
        if (rc == WAIT_OBJECT_0 || rc == WAIT_ABANDONED)
            j = storage.journal;
    }
    ~Access()
    {
        if (j)
            ReleaseMutex(mutex);
    }
};
uint64_t Stamp(FILETIME time)
{
    return (uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}
uint64_t Now()
{
    FILETIME t;
    GetSystemTimePreciseAsFileTime(&t);
    return Stamp(t);
}
uint64_t Birth(HANDLE process)
{
    FILETIME t{}, end{}, kernel{}, user{};
    return GetProcessTimes(process, &t, &end, &kernel, &user) ? Stamp(t) : 0;
}
bool Alive(const Snapshot &row)
{
    winrt::handle process(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, row.pid));
    if (!process)
        return GetLastError() == ERROR_ACCESS_DENIED;
    return WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT && Birth(process.get()) == row.birth;
}
template <size_t N> void Copy(wchar_t (&buffer)[N], std::wstring_view text)
{
    auto n = std::min(N - 1, text.size());
    std::fill_n(buffer, N, 0);
    if (n)
        std::copy_n(text.data(), n, buffer);
    buffer[n] = 0;
}
Snapshot *Find(Journal &j, std::wstring_view id)
{
    for (auto &row : j.entries)
        if (row.state != State::Empty && id == std::wstring_view(row.id, 36))
            return &row;
    return nullptr;
}
} // namespace
// До публикации показываем предложенное имя. После разрешения конфликтов
// итоговое имя берём из опубликованного пути, включая суффикс копии.
fs::path ArchivePath(const Operation &job, bool finished)
{
    if (!job.create)
        return job.source;
    if (finished)
        return job.published;
    if (!job.output.empty())
        return job.output;
    std::error_code ec;
    auto name = fs::is_directory(job.source, ec) ? job.source.filename() : job.source.stem();
    return job.source.parent_path() / (name.wstring() + L"." + zylDefaultFormat(job.options.format)->ext);
}

void Activity::Begin(const Operation &job)
{
    if (*data.id)
        return;
    GUID guid{};
    winrt::check_hresult(CoCreateGuid(&guid));
    auto id = winrt::to_hstring(winrt::guid(guid));
    Copy(data.id, std::wstring_view(id).substr(1, 36));
    CharLowerBuffW(data.id, 36);
    Copy(data.archive, ArchivePath(job, false).filename().wstring());
    data.kind = job.convert                             ? Kind::Convert
                : job.test                                ? Kind::Test
                : job.repair                            ? Kind::Repair
                : job.change != Operation::Change::None ? Kind::Edit
                : job.create                            ? Kind::Pack
                                                        : Kind::Extract;
    data.pid = GetCurrentProcessId();
    data.birth = Birth(GetCurrentProcess());
    data.created = Now();
    data.state = State::Queued;
    SavePlan(data.id, job);
    Publish();
}

bool Activity::Restart(const Snapshot &previous)
{
    Access access;
    auto row = access.j ? Find(*access.j, std::wstring_view(previous.id, 36)) : nullptr;
    if (*data.id || !row || row->updated != previous.updated ||
        (row->state != State::Failed && row->state != State::Interrupted) || !HasPlan(row->id))
        return false;
    Copy(data.id, row->id);
    Copy(data.archive, row->archive);
    data.kind = row->kind;
    data.pid = GetCurrentProcessId();
    data.birth = Birth(GetCurrentProcess());
    data.created = data.updated = Now();
    data.state = State::Queued;
    *row = data;
    return true;
}
void Activity::Publish()
{
    Access access;
    if (!access.j)
    {
        ForgetPlan(data.id);
        return;
    }
    auto row = Find(*access.j, data.id);
    if (!row)
    {
        for (auto &entry : access.j->entries)
        {
            if (entry.state == State::Empty)
            {
                row = &entry;
                break;
            }
            if (!entry.Active() && (!row || entry.created < row->created))
                row = &entry;
        }
    }
    else
        data.request = row->request;
    data.updated = Now();
    if (row)
    {
        if (row->state != State::Empty && std::wstring_view(row->id, 36) != data.id)
            ForgetPlan(std::wstring_view(row->id, 36));
        *row = data;
        Recent(access.j->entries, ForgetPlan);
    }
    else
        ForgetPlan(data.id);
}
Request Activity::Update(State state, int percent, std::wstring_view file, uint64_t elapsed, bool canPause)
{
    auto now = std::chrono::steady_clock::now();
    if (now < next && state == data.state)
        return Request::None;
    next = now + std::chrono::milliseconds(100);
    data.state = state;
    data.percent = std::clamp(percent, 0, 99);
    data.canPause = canPause;
    data.elapsed = elapsed;
    if (!file.empty())
        Copy(data.file, file.substr(file.find_last_of(L"/\\") + 1));
    Access access;
    if (!access.j)
        return Request::None;
    auto row = Find(*access.j, data.id);
    if (!row)
        return Request::None;
    auto command = row->request;
    data.request = Request::None;
    data.updated = Now();
    *row = data;
    return command;
}
void Activity::Finish(const Operation &job, State state, uint64_t elapsed)
{
    if (!data.Active())
        return;
    if (state != State::Failed && state != State::Interrupted)
        ForgetPlan(data.id);
    data.state = state;
    data.elapsed = elapsed;
    std::fill(std::begin(data.file), std::end(data.file), 0);
    if (state == State::Done)
    {
        data.percent = 100;
        auto archive = ArchivePath(job, true);
        Copy(data.archive, archive.filename().wstring());
        std::error_code ec;
        auto size = fs::file_size(archive, ec);
        if (!ec)
            data.size = size;
    }
    Publish();
}
Activity::~Activity()
{
    if (data.Active())
    {
        ForgetPlan(data.id);
        data.state = State::Cancelled;
        Publish();
    }
}
void ClearFinished(const std::vector<Snapshot> &displayed)
{
    Access access;
    if (access.j)
        ClearDisplayed(access.j->entries, displayed, ForgetPlan);
}
std::vector<Snapshot> Activities()
{
    std::vector<Snapshot> rows;
    ReadActivities(rows);
    return rows;
}
bool ReadActivities(std::vector<Snapshot> &rows)
{
    Access access;
    if (!access.j)
        return false;
    for (auto &row : access.j->entries)
    {
        if (row.state == State::Empty)
            continue;
        row.id[36] = row.archive[259] = row.file[259] = 0;
        if (row.Active() && !Alive(row))
        {
            // Запрошенную отмену не предлагаем восстановить после аварии владельца.
            row.state = row.request == Request::Cancel ? State::Cancelled : State::Interrupted;
            if (row.state == State::Cancelled)
                ForgetPlan(row.id);
            row.request = Request::None;
        }
    }
    auto recent = Recent(access.j->entries, ForgetPlan);
    rows.clear();
    rows.reserve(recent.size());
    for (auto row : recent)
        rows.push_back(*row);
    return true;
}
bool Dismiss(std::wstring_view id)
{
    Access access;
    auto row = access.j ? Find(*access.j, id) : nullptr;
    if (!row || row->Active())
        return false;
    ForgetPlan(id);
    *row = {};
    if (id == std::wstring_view(access.j->focus, 36))
        access.j->focus[0] = 0;
    return true;
}
bool Control(std::wstring_view id, Request request)
{
    Access access;
    auto row = access.j ? Find(*access.j, id) : nullptr;
    if (!row || !row->Active() || row->request == Request::Cancel)
        return false;
    row->request = request;
    return true;
}
bool FocusCenter(std::wstring_view id)
{
    Access access;
    if (!access.j || !Find(*access.j, id))
        return false;
    auto hwnd = reinterpret_cast<HWND>(access.j->window);
    if (!hwnd || !GetPropW(hwnd, L"ZylCenter"))
        return false;
    Copy(access.j->focus, id);
    ShowWindowAsync(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(hwnd);
    return true;
}
std::wstring CenterRequest(HWND window, bool detach)
{
    Access access;
    if (!access.j)
        return {};
    auto &j = *access.j;
    auto target = reinterpret_cast<HWND>(j.window);
    if (detach)
    {
        if (target == window)
            j.window = 0;
        return {};
    }
    if (!target || !GetPropW(target, L"ZylCenter") || (!j.focus[0] && GetForegroundWindow() == window))
        j.window = reinterpret_cast<uint64_t>(window);
    if (reinterpret_cast<HWND>(j.window) != window || !j.focus[0])
        return {};
    auto id = std::wstring(j.focus, 36);
    j.focus[0] = 0;
    return id;
}
} // namespace transfer
