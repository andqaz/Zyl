// Объединяет ядро и дочерние кодировщики в Windows Job. Закрытие последнего дескриптора завершает всё дерево.
using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
namespace Zyl.Desktop;

internal sealed class ProcessJob : IDisposable
{
    // Время жизни задания определяется последним открытым дескриптором.
    private readonly SafeFileHandle handle;
    [StructLayout(LayoutKind.Sequential)]
    private struct BasicLimits
    {
        // Лимиты процессорного времени процесса и задания образуют первые поля структуры Win32.
        public long ProcessTime, JobTime;
        // Битовая маска определяет, какие поля лимитов Windows применит.
        public uint Flags;
        // Минимальный и максимальный рабочий набор имеют размер указателя.
        public nuint MinWorkingSet, MaxWorkingSet;
        // Предел числа одновременно активных процессов.
        public uint ActiveLimit;
        // Маска допустимых процессоров имеет разрядность платформы.
        public nuint Affinity;
        // Класс приоритета и планирования следуют раскладке структуры SDK.
        public uint Priority, Scheduling;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct Limits
    {
        // Базовые лимиты встроены в начало расширенных.
        public BasicLimits Basic;
        // Шесть счётчиков I/O хранят число операций и байтов каждого вида в порядке ABI.
        public ulong ReadOps, WriteOps, OtherOps, ReadBytes, WriteBytes, OtherBytes;
        // Лимиты и пики памяти процесса и задания заданы в байтах.
        public nuint ProcessMemory, JobMemory, PeakProcessMemory, PeakJobMemory;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern SafeFileHandle CreateJobObjectW(IntPtr attributes, IntPtr name);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetInformationJobObject(SafeFileHandle job, int type, ref Limits limits, int size);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool AssignProcessToJobObject(SafeFileHandle job, SafeProcessHandle process);

    internal ProcessJob()
    {
        handle = CreateJobObjectW(IntPtr.Zero, IntPtr.Zero);
        if (handle.IsInvalid) throw new Win32Exception();
        // Флаг KILL_ON_JOB_CLOSE обеспечивает отмену всего дерева.
        var limits = new Limits { Basic = new BasicLimits { Flags = 0x2000 } }; // JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        if (!SetInformationJobObject(handle, 9, ref limits, Marshal.SizeOf<Limits>()))
        {
            // Последняя ошибка фиксируется до закрытия дескриптора.
            var error = new Win32Exception(); handle.Dispose(); throw error;
        }
    }

    internal void Attach(Process child)
    {
        if (!AssignProcessToJobObject(handle, child.SafeHandle)) throw new Win32Exception();
    }

    public void Dispose() => handle.Dispose();
}
