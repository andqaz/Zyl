// Общий лимит одновременных операций в сеансе Windows. Владение
// освобождается ОС и при аварийном завершении процесса.
#include "OperationQueue.h"
#include <bit>
#include <system_error>

namespace {
// Windows разрешает владельцу повторно захватывать тот же мьютекс.
// На одном диспетчере WinUI несколько заданий делят один поток.
thread_local unsigned localSlots{};
thread_local bool localTurn{};

bool parallelCapacity()
{
    // На два автоматических упаковщика резервируем по восемь работников
    // и по 256 МиБ свободной памяти на работника, как в internal/workload.
    constexpr unsigned workers = 2 * 8;
    constexpr ULONGLONG reserve = workers * (256ULL << 20);
    DWORD_PTR available{}, system{};
    MEMORYSTATUSEX memory{sizeof(memory)};
    return GetProcessAffinityMask(GetCurrentProcess(), &available, &system) &&
           std::popcount(available) >= workers && GlobalMemoryStatusEx(&memory) &&
           memory.ullAvailPhys >= reserve;
}
}

OperationQueue::OperationQueue()
    : first(CreateMutexW(nullptr, FALSE, L"Local\\Zyl.Work.1")),
      second(CreateMutexW(nullptr, FALSE, L"Local\\Zyl.Work.2")),
      turn(CreateMutexW(nullptr, FALSE, L"Local\\Zyl.Work.Turn"))
{
    if (!first.value || !second.value || !turn.value)
        throw std::system_error(GetLastError(), std::system_category());
}

OperationQueue::~OperationQueue()
{
    release();
}

bool OperationQueue::acquire()
{
    if (held) return true;
    // Головное окно удерживает очередь до запуска, чтобы новые задания
    // не перехватывали свободное место у ожидающего обеих позиций.
    if (!waiting) {
        if (localTurn) return false;
        DWORD result = WaitForSingleObject(turn.value, 0);
        if (result == WAIT_TIMEOUT) return false;
        if (result == WAIT_FAILED) throw std::system_error(GetLastError(), std::system_category());
        waiting = true;
        localTurn = true;
    }
    HANDLE slots[]{first.value, second.value};
    const bool exclusive = !parallelCapacity();
    if (localSlots == 3 || (exclusive && localSlots)) return false;
    DWORD result = localSlots ? WaitForSingleObject(slots[localSlots == 1 ? 1 : 0], 0)
                              : WaitForMultipleObjects(2, slots, exclusive, 0);
    if (result == WAIT_TIMEOUT) return false;
    if (result == WAIT_FAILED) throw std::system_error(GetLastError(), std::system_category());
    if (result >= WAIT_ABANDONED_0) result -= WAIT_ABANDONED_0;
    held = localSlots ? (3u ^ localSlots) : exclusive ? 3u : 1u << result;
    localSlots |= held;
    ReleaseMutex(turn.value);
    localTurn = false;
    waiting = false;
    return true;
}

void OperationQueue::release()
{
    if (held & 1) ReleaseMutex(first.value);
    if (held & 2) ReleaseMutex(second.value);
    if (waiting) {
        ReleaseMutex(turn.value);
        localTurn = false;
    }
    localSlots &= ~held;
    waiting = false;
    held = 0;
}

bool OperationQueue::active(HANDLE job)
{
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
    return QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &info, sizeof(info), nullptr)
           && info.ActiveProcesses != 0;
}

bool OperationQueue::freeze(HANDLE job, bool paused)
{
    // JobObjectFreezeInformation отсутствует в публичном SDK. Проверяем
    // поддержку на пустом Job до показа кнопки. Сам диалог вне этого Job.
    constexpr auto freezeClass = static_cast<JOBOBJECTINFOCLASS>(18);
    struct FreezeInfo {
        ULONG operation;
        BOOLEAN freeze, swap;
        BYTE reserved[2];
        ULONG highEdgeFilter, lowEdgeFilter;
    } request{1, static_cast<BOOLEAN>(paused)};
    return SetInformationJobObject(job, freezeClass, &request, sizeof(request)) != FALSE;
}
