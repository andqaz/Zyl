// Извлекает выделенные записи в рабочую папку на целевом томе. Проверенные файлы и папки
// публикуются переименованием, так что отмена декодирования не оставляет частичных результатов.
#include "ExtractSelection.h"
#include "../Progress/ExtractMerge.h"
#include "../Progress/UpdateInputs.h"
#include "../Progress/resource.h"
#include "EntryStream.h"
#include "Process.h"
#include <future>
#include <mutex>
#include <winrt/base.h>

namespace
{
struct Item
{
    Entry entry;
    fs::path relative;
};

bool Stopped(const Operation &op)
{
    return WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0;
}

struct Counter
{
    HWND window;
    uint64_t total, done{};
    int previous{-1};
    std::mutex mutex;

    void Add(uint64_t bytes)
    {
        std::lock_guard guard(mutex);
        done += bytes;
        int percent = total ? int(100.0 * done / total) : 0;
        if (percent != previous)
        {
            previous = percent;
            PostMessageW(window, WM_ZYL_PROGRESS, percent, 0);
        }
    }
};

void Decode(const Item &item, const fs::path &target, Operation &op, Counter &progress)
{
    Handle file(CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (file.value == INVALID_HANDLE_VALUE)
        throw std::system_error(GetLastError(), std::system_category());
    winrt::com_ptr<IStream> stream;
    winrt::check_hresult(
        CreateEntryStream(op.options.home / L"7z.exe", op.source, item.entry, op.password, stream.put(), &op));
    std::vector<BYTE> buffer(128 * 1024);
    for (;;)
    {
        if (Stopped(op))
            return;
        ULONG n{};
        auto hr = stream->Read(buffer.data(), (ULONG)buffer.size(), &n);
        if (FAILED(hr))
            throw std::runtime_error(Utf8(item.entry.name + L"\n" + op.options.text(L"SelectionReadError")));
        if (n)
        {
            DWORD written;
            if (!WriteFile(file.value, buffer.data(), n, &written, nullptr) || written != n)
                throw std::system_error(GetLastError(), std::system_category());
            progress.Add(n);
        }
        if (hr == S_FALSE)
            break;
    }
}

void Extract(HWND window, Operation &op, const std::vector<Item> &items, fs::file_time_type stamp)
{
    if (op.password.empty() && std::any_of(items.begin(), items.end(), [](auto &i) { return i.entry.encrypted; }))
    {
        op.needsPassword = true;
        return;
    }
    Handle snapshot(CreateFileW(op.source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    if (snapshot.value == INVALID_HANDLE_VALUE || fs::last_write_time(op.source) != stamp)
        throw std::runtime_error(Utf8(op.options.text(L"UpdateLocked")));
    std::vector<const Item *> files;
    Counter progress{window, 0};
    for (auto &item : items)
    {
        if (!item.entry.folder)
        {
            files.push_back(&item);
            progress.total += item.entry.size;
        }
    }
    auto stage = Workspace(op.output);
    try
    {
        for (auto &item : items)
        {
            if (Stopped(op))
                break;
            fs::create_directories(stage / (item.entry.folder ? item.relative : item.relative.parent_path()));
        }
        size_t workers = op.options.extractThreads ? op.options.extractThreads
                                                   : std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
        std::atomic<size_t> next{};
        std::atomic<bool> failed{};
        std::vector<std::future<void>> work;
        for (size_t i = 0; i < std::min(workers, files.size()); ++i)
            work.push_back(std::async(std::launch::async, [&] {
                try
                {
                    while (!failed && !Stopped(op))
                    {
                        auto index = next.fetch_add(1);
                        if (index >= files.size())
                            break;
                        auto &item = *files[index];
                        Decode(item, stage / item.relative, op, progress);
                    }
                }
                catch (...)
                {
                    failed = true;
                    throw;
                }
            }));
        for (auto &worker : work)
            worker.get();
        PublishExtracted(window, op, stage, op.output, true);
    }
    catch (...)
    {
        fs::remove_all(stage);
        throw;
    }
    fs::remove_all(stage);
}
} // namespace

std::shared_ptr<Operation> PlanSelection(const Options &options, const Session &session,
                                         const std::vector<Entry> &catalog, const std::wstring &folder,
                                         const std::vector<std::wstring> &selected, const fs::path &destination)
{
    std::set<std::wstring> wanted, found, unique;
    for (auto &name : selected)
        wanted.insert(MemberPath(name));
    std::vector<Item> items;
    for (auto entry : catalog)
    {
        auto &name = entry.name;
        std::replace(name.begin(), name.end(), L'\\', L'/');
        while (!name.empty() && name.back() == L'/')
            name.pop_back();
        if (!name.starts_with(folder) || name.size() <= folder.size())
            continue;
        bool match = false;
        for (auto part = name; !part.empty();)
        {
            if (wanted.contains(part))
            {
                match = true;
                found.insert(part);
            }
            auto slash = part.rfind(L'/');
            if (slash == part.npos)
                break;
            part.resize(slash);
        }
        if (!match)
            continue;
        MemberPath(name);
        auto relative = MemberPath(name.substr(folder.size()));
        if (!unique.insert(relative).second)
            throw std::runtime_error(Utf8(options.text(L"Invalid")));
        items.push_back({std::move(entry), relative});
    }
    if (items.empty() || found != wanted)
        throw std::runtime_error(Utf8(options.text(L"Invalid")));
    auto op = std::make_shared<Operation>();
    op->source = session.archive;
    op->output = destination;
    op->password = session.password;
    op->options = options;
    op->extractSelection = [items = std::move(items), stamp = session.stamp](HWND window, Operation &op) {
        Extract(window, op, items, stamp);
    };
    return op;
}
