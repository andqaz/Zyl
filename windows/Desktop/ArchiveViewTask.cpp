// Связывает рабочий поток индекса с циклом сообщений Win32.
// Уведомление не содержит указателей и безопасно при смене архива.
#include "ArchiveViewTask.h"
#include <winrt/base.h>

ArchiveViewTask::ArchiveViewTask(HWND w, const ArchiveIndex &idx, const std::vector<Entry> &files)
    : window(w), index(idx), entries(files), worker([this](std::stop_token stop) { run(stop); })
{
}

ArchiveViewTask::~ArchiveViewTask()
{
    worker.request_stop();
    cancel.request_stop();
}

void ArchiveViewTask::submit(std::wstring root, std::wstring text, int column, bool descending)
{
    {
        std::lock_guard lock(mutex);
        cancel.request_stop();
        cancel = std::stop_source{};
        ready.reset();
        error = nullptr;
        pending = Query{std::move(root), std::move(text), column, descending, cancel.get_token()};
    }
    wake.notify_one();
}

std::optional<ArchiveRows> ArchiveViewTask::take()
{
    std::lock_guard lock(mutex);
    if (error) std::rethrow_exception(std::exchange(error, nullptr));
    return std::exchange(ready, std::nullopt);
}

void ArchiveViewTask::run(std::stop_token shutdown)
{
    FolderOrder cache;
    while (!shutdown.stop_requested()) {
        std::unique_lock lock(mutex);
        if (!wake.wait(lock, shutdown, [this] { return pending.has_value(); })) return;
        auto request = std::move(*pending);
        pending.reset();
        lock.unlock();

        ArchiveRows rows;
        std::exception_ptr failure;
        try {
            // Только сортировка по типу обращается к Shell.
            const bool shell = request.column == 1;
            if (shell) winrt::init_apartment();
            struct Scope { bool active; ~Scope() { if (active) winrt::uninit_apartment(); } } scope{shell};
            rows = index.rows(entries, request.root, request.text, request.column, request.descending, request.stop, &cache);
        } catch (...) {
            failure = std::current_exception();
        }
        lock.lock();
        if (request.stop.stop_requested()) continue;
        ready = std::move(rows);
        error = failure;
        PostMessageW(window, completed, 0, 0);
    }
}
