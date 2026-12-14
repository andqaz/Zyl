// Проверяет журнал повторов на Windows в изолированной тестовой сборке.
// Проверка запускается с отдельным каталогом и не очищает чужие карточки.
#include "../Desktop/ExtractSelection.h"
#include "../Desktop/ZipSelection.h"
#include "../WinUIPrototype/SmallZipCatalog.h"
#include "../WinUIPrototype/Activity.h"
#include "../WinUIPrototype/RetryPlan.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <winrt/base.h>

namespace
{
using namespace transfer;
void Check(bool ok)
{
    if (!ok)
        throw std::runtime_error("Retry invariant");
}
Snapshot Lookup(const std::wstring &id)
{
    for (auto &row : Activities())
        if (id == row.id)
            return row;
    throw std::runtime_error("Missing activity");
}
// Проверяем сам пакетный путь отдельно, чтобы резервный декодер не скрывал регрессии.
void TestZipBatch(Operation &job, const std::vector<Entry> &entries, const fs::path &base)
{
    auto stage = base / L"batch";
    Check(fs::create_directory(stage));
    Handle file(CreateFileW(job.source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    Check(file.value != INVALID_HANDLE_VALUE);
    auto found = std::find_if(entries.begin(), entries.end(), [](const Entry &e) { return e.name == L"root/item.txt"; });
    Check(found != entries.end());
    SelectionItem item{*found, L"item.txt"};
    uint64_t bytes{};
    auto run = [&] {
        Check(SetFilePointerEx(file.value, {}, nullptr, FILE_BEGIN));
        return TryZipSelection(file.value, job, stage, {&item}, [&](uint64_t n) { bytes += n; });
    };
    item.entry.encrypted = true;
    Check(!run());
    item.entry.encrypted = false;
    ++item.entry.size;
    Check(!run() && fs::is_empty(stage));
    --item.entry.size;
    Check(SetEvent(job.cancel.value));
    bool cancelled = false;
    try
    {
        run();
    }
    catch (const std::runtime_error &)
    {
        cancelled = true;
    }
    Check(cancelled && fs::is_empty(stage));
    Check(ResetEvent(job.cancel.value));
    Check(run() && bytes == item.entry.size && fs::file_size(stage / item.relative) == bytes);
}

// Обе стороны порога 256 КиБ проверяются на разных ZIP с одинаковой структурой.
// Прямая проверка исключает незаметный переход к запуску декодера для каждой записи.
void TestBufferedSelection(const fs::path &base)
{
    Operation job;
    job.source = base / L"sample.zip";
    job.archiveSize = fs::file_size(job.source);
    job.options.home = fs::current_path() / L"build" / L"Zyl.WinUI";
    InitJob(job);
    Handle file(CreateFileW(job.source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    Check(file.value != INVALID_HANDLE_VALUE);
    std::vector<SelectionItem> items;
    uint64_t expected{};
    for (auto &entry : Catalog(job.options, job.source, {}))
    {
        if (!entry.folder && entry.name.starts_with(L"keep/"))
        {
            expected += entry.size;
            items.push_back({entry, std::to_wstring(items.size())});
        }
    }
    Check(items.size() >= 12);
    std::vector<const SelectionItem *> files;
    for (const auto &item : items)
        files.push_back(&item);
    auto stage = base / L"batch";
    Check(fs::create_directory(stage));
    std::atomic<uint64_t> bytes{};
    Check(TryZipSelection(file.value, job, stage, files, [&](uint64_t n) { bytes += n; }));
    Check(bytes == expected);
    for (const auto &item : items)
        Check(fs::file_size(stage / item.relative) == item.entry.size);
}

// Проверяем реальное чтение каталога после потери исходного сеанса. Тестовая
// папка содержит sample.zip и создаётся отдельно для каждого запуска.
void TestSelection(const fs::path &base)
{
    Session session{};
    session.archive = base / L"sample.zip";
    session.size = fs::file_size(session.archive);
    session.stamp = fs::last_write_time(session.archive);
    session.codePage = CP_UTF8;
    Options options;
    options.home = fs::current_path() / L"build" / L"Zyl.WinUI";
    auto entries = Catalog(options, session.archive, {}, session.codePage);
    // Явная кодировка выше гарантирует контрольное чтение через ядро.
    std::wstring label;
    auto compact = SmallZipCatalog(session.archive, &label, {});
    Check(compact && label == L"UTF-8" && compact->size() == entries.size());
    for (size_t i = 0; i < entries.size(); ++i)
    {
        const auto &a = entries[i];
        const auto &b = compact->at(i);
        Check(a.name == b.name && a.size == b.size && a.modifiedDay == b.modifiedDay &&
              a.encrypted == b.encrypted && a.folder == b.folder);
    }
    auto op = PlanSelection(options, session, entries, L"root/", {L"root/тест", L"root/item.txt"}, base / L"out");
    InitJob(*op);
    TestZipBatch(*op, entries, base);
    // Отмена из обработчика первого файла имитирует нажатие в процессе записи.
    // До публикации ни одна из частей выборки не должна стать видна пользователю.
    Check(fs::create_directory(op->output));
    op->currentFile = [&](std::wstring_view) { SetEvent(op->cancel.value); };
    bool stopped = false;
    try
    {
        op->extractSelection(nullptr, *op);
    }
    catch (const std::runtime_error &)
    {
        stopped = WaitForSingleObject(op->cancel.value, 0) == WAIT_OBJECT_0;
    }
    Check(stopped && op->published.empty() && fs::is_empty(op->output));
    op->currentFile = {};
    Check(ResetEvent(op->cancel.value));
    Activity first;
    first.Begin(*op);
    auto id = first.Id();
    first.Finish(*op, State::Failed, 0);
    op.reset();
    Operation retry;
    retry.options = options;
    Check(!LoadPlan(id, retry) && retry.extractSelection && retry.folder == L"root/" &&
          retry.selected.size() == 2 && retry.codePage == CP_UTF8 && retry.output == base / L"out");
    InitJob(retry);
    Check(fs::is_empty(retry.output));
    auto reject = [&] {
        try
        {
            retry.extractSelection(nullptr, retry);
        }
        catch (const std::exception &)
        {
            Check(fs::is_empty(retry.output));
            return;
        }
        throw std::runtime_error("Unsafe selection accepted");
    };
    ++retry.archiveSize;
    reject();
    --retry.archiveSize;
    retry.archiveStamp += fs::file_time_type::duration(1);
    reject();
    retry.archiveStamp = session.stamp;
    retry.selected.push_back(L"root/missing");
    reject();
    retry.selected.pop_back();
    Activity second;
    Check(second.Restart(Lookup(id)));
    retry.extractSelection(nullptr, retry);
    Check(!retry.published.empty());
    Check(fs::exists(retry.output / L"тест" / L"inner.txt") && fs::exists(retry.output / L"item.txt"));
    second.Finish(retry, State::Done, 1);
    Check(!HasPlan(id) && Dismiss(id));
    std::cout << "Selection, catalog, size, timestamp, missing member, cleanup OK\n";
}

void Test(const fs::path &base)
{
    Operation job;
    job.source = base / L"тест";
    job.create = true;
    job.selected = {job.source.wstring(), (base / L"қазақ").wstring()};
    job.password = L"test-only-secret";
    job.output = base / L"data.zip";
    job.destinationMode = Operation::Destination::Replace;
    job.options.conflict = ConflictAction::Replace;
    job.volumeMiB = 50;
    job.options.level = 2;
    Activity first;
    first.Begin(job);
    auto id = first.Id();
    Check(HasPlan(id));
    first.Finish(job, State::Failed, 10);
    auto row = Lookup(id);
    Operation restored;
    Check(LoadPlan(id, restored));
    Check(restored.password.empty() && restored.create && restored.source == job.source &&
          restored.selected == job.selected);
    Check(restored.options.level == 2 && restored.output == job.output && restored.volumeMiB == 50);
    Check(restored.destinationMode == Operation::Destination::Exact &&
          restored.options.conflict == ConflictAction::Ask);
    Activity retry, other;
    Check(retry.Restart(row) && !other.Restart(row));
    retry.Finish(restored, State::Failed, 12);
    Check(!other.Restart(row));
    Check(other.Restart(Lookup(id)));
    other.Finish(restored, State::Done, 15);
    Check(!HasPlan(id) && Lookup(id).state == State::Done);
    Check(Dismiss(id));
    Activity cancelled;
    cancelled.Begin(job);
    cancelled.Finish(job, State::Cancelled, 0);
    Check(!HasPlan(cancelled.Id()) && Dismiss(cancelled.Id()));
    Activity dismissed;
    dismissed.Begin(job);
    dismissed.Finish(job, State::Failed, 0);
    Check(Dismiss(dismissed.Id()) && !HasPlan(dismissed.Id()));
    job.change = Operation::Change::Batch;
    Activity edit;
    edit.Begin(job);
    Check(!HasPlan(edit.Id()));
    edit.Finish(job, State::Failed, 0);
    Check(Dismiss(edit.Id()));
    std::cout
        << "Secrets, overwrite, settings, stale attempts, duplicate claim, success, cancel, dismissal, edits OK\n";
}
} // namespace
int wmain(int argc, wchar_t **argv)
{
    if (argc != 3)
        return 2;
    winrt::init_apartment();
    try
    {
        fs::path base = fs::absolute(argv[2]);
        std::wstring mode = argv[1];
        if (mode == L"test")
            Test(base);
        else if (mode == L"selection")
            TestSelection(base);
        else if (mode == L"buffered")
            TestBufferedSelection(base);
        else if (mode == L"list")
        {
            for (auto &r : Activities())
                std::wcout << r.archive << L" " << unsigned(r.state) << L" " << HasPlan(r.id) << L"\n";
        }
        else if (mode == L"seed")
        {
            for (auto name : {L"valid.zip", L"bad.zip", L"already.zip", L"interrupted.zip"})
            {
                Operation op;
                op.source = base / name;
                op.output = base / L"out" / name;
                Activity a;
                a.Begin(op);
                if (op.source.filename() == L"interrupted.zip")
                    ExitProcess(0);
                a.Finish(op, op.source.filename() == L"already.zip" ? State::Done : State::Failed, 0);
            }
        }
        else
            return 2;
        return 0;
    }
    catch (...)
    {
        std::wcerr << winrt::to_message().c_str() << L"\n";
        return 1;
    }
}
