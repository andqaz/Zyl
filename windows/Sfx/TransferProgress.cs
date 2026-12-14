// Считает долю обработанных данных для обеих операций SFX. Пустые записи
// учитываются по одной единице. Последний процент относится к сохранению результата.
using System;
using System.Diagnostics;

namespace Zyl.Sfx
{
    internal sealed class TransferProgress
    {
        readonly Action<string, int> report;
        readonly Stopwatch interval = new Stopwatch();
        long total, processed;

        internal TransferProgress(Action<string, int> report) { this.report = report; }

        internal void Count(long size) { total = checked(total + Math.Max(1, size)); }

        internal void Advance(string name, long units)
        {
            lock (interval)
            {
                processed = checked(processed + units);
                if (interval.IsRunning && interval.ElapsedMilliseconds < 65) return;
                interval.Restart();
                report(name, (int)Math.Min(99, 100.0 * processed / total));
            }
        }
    }
}
