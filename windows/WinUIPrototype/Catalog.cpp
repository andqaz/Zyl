// Читает двоичный каталог общего ядра Zyl и передаёт выдачу потоку WinUI.
// Хранит один актуальный запрос, отменяя устаревшие фильтры и сортировки.
#include "../Desktop/ArchiveDrop.h"
#include "../Desktop/Process.h"
#include "ArchiveActivation.h"
#include "Locale.h"
#include "Prompts.h"
#include "Shell.h"
#include <shlwapi.h>
#include "WorkerApartment.h"
using namespace std::chrono_literals;

namespace
{
std::shared_ptr<ViewData> MakeView(std::shared_ptr<CatalogData> data, std::wstring prefix, std::wstring query,
                                   int column, bool reverse, std::stop_token stop)
{
    auto rows = data->index.rows(data->entries, prefix, query, column, reverse, stop);
    return std::make_shared<ViewData>(ViewData{data, std::move(rows), std::move(prefix)});
}
} // namespace

void CatalogRead::Start(fs::path home, fs::path path, std::wstring password, unsigned page, std::wstring prefix,
                        int sort, bool desc)
{
    CatalogPreview preview;
    first = preview.get_future();
    std::packaged_task<std::shared_ptr<ViewData>(std::stop_token)> work(
        [home, path, password, page, prefix, preview = std::move(preview), sort, desc](std::stop_token stop) mutable {
            WorkerApartment apartment;
            Options local;
            local.home = home;
            std::wstring label;
            auto files = Catalog(local, path, password, page, &label, nullptr, &preview, stop);
            auto data = std::make_shared<CatalogData>(std::move(files), stop);
            data->autoEncoding = std::move(label);
            return MakeView(data, data->index.containsFolder(prefix) ? prefix : L"", L"", sort, desc, stop);
        });
    result = work.get_future();
    worker = std::jthread(std::move(work));
}

void Shell::Open(fs::path path, std::wstring password, unsigned page, std::vector<fs::path> chain, std::wstring prefix,
                 CatalogRead *early)
{
    if (path.empty() || loading || packing)
        return;
    std::error_code ec;
    path = fs::absolute(path, ec).lexically_normal();
    if (ec)
    {
        RejectDestination();
        Dialog(Tr(L"Открытие архива"), Tr(L"Файл не найден."));
        return;
    }
    ArchiveState next;
    next.chain = std::move(chain);
    auto &candidate = next.session;
    candidate.archive = path;
    candidate.password = password;
    candidate.codePage = page;
    // При открытии вложенных архивов защищаем и исходный файл, и временные копии.
    for (size_t i = 0; i <= next.chain.size(); ++i)
    {
        if (early && early->lock)
        {
            next.locks.push_back(std::move(early->lock));
            continue;
        }
        const auto &source = i < next.chain.size() ? next.chain[i] : path;
        auto lock = std::make_unique<Handle>();
        lock->value = CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (lock->value == INVALID_HANDLE_VALUE)
        {
            const auto code = GetLastError();
            destination.reset();
            UpdateHistory();
            Dialog(Tr(L"Открытие архива"), winrt::hresult_error(HRESULT_FROM_WIN32(code)).message());
            if (!visible && !directory.empty())
                Browse(directory);
            return;
        }
        next.locks.push_back(std::move(lock));
    }
    candidate.stamp = fs::last_write_time(path, ec);
    if (!ec)
        candidate.size = fs::file_size(path, ec);
    if (!ec)
        next.outerStamp = next.chain.empty() ? candidate.stamp : fs::last_write_time(next.chain.front(), ec);
    if (ec)
    {
        destination.reset();
        UpdateHistory();
        Dialog(Tr(L"Открытие архива"), Tr(L"Не удалось получить размер архива."));
        return;
    }
    CloseComposer();
    opening = std::move(next);
    worker.request_stop();
    loading = true;
    item<controls::CommandBar>(L"Tools").IsEnabled(false);
    list.IsEnabled(false);
    UpdateHistory();
    reset = true;
    CloseSearch();
    reset = false;
    RemovePropW(hwnd, L"ZylComplete");
    RemovePropW(hwnd, L"ZylRows");
    item<controls::ProgressBar>(L"Loading").Visibility(ui::Visibility::Visible);
    CatalogRead localRead;
    if (!early || !early->result.valid())
    {
        localRead.Start(options.home, path, password, page, prefix, column, reverse);
        early = &localRead;
    }
    first = std::move(early->first);
    result = std::move(early->result);
    worker = std::move(early->worker);
    timer.Start();
}

void Shell::Refresh()
{
    if (loading || reset || !catalog || packing)
        return;
    worker.request_stop();
    auto query = std::wstring(search.Text());
    auto prefix = !Disk() && !query.empty() && wholeArchive ? std::wstring{} : folder;
    std::packaged_task<std::shared_ptr<ViewData>(std::stop_token)> work(
        [data = catalog, prefix, query, sort = column, desc = reverse](std::stop_token stop) {
            WorkerApartment apartment;
            return MakeView(data, prefix, query, sort, desc, stop);
        });
    result = work.get_future();
    worker = std::jthread(std::move(work));
    timer.Start();
}

void Shell::Tick()
{
    if (packing)
        return;
    try
    {
        if (result.valid() && result.wait_for(0ms) == std::future_status::ready)
        {
            timer.Stop();
            first = {};
            auto view = result.get();
            if (opening)
            {
                opening->session.autoEncoding = std::move(view->data->autoEncoding);
                AcceptArchive();
            }
            if (!nextDirectory.empty())
            {
                directory = std::exchange(nextDirectory, {});
                archiveLocks.clear();
                archive.clear();
                parents.clear();
                session = {};
                folder.clear();
                reset = true;
                CloseSearch();
                reset = false;
            }
            if (loading)
            {
                folder = view->prefix;
                BindZipEncoding();
            }
            constexpr size_t largeCatalog = 50000;
            if (catalog && catalog != view->data && catalog->entries.size() >= largeCatalog)
            {
                releaseMemory.Stop();
                releaseMemory.Start();
            }
            catalog = view->data;
            loading = false;
            item<controls::CommandBar>(L"Tools").IsEnabled(true);
            RecordLocation();
            Display(std::move(view), true);
            item<controls::ProgressBar>(L"Loading").Visibility(ui::Visibility::Collapsed);
        }
        else if (first.valid() && first.wait_for(0ms) == std::future_status::ready)
        {
            auto preview = first.get();
            if (!catalog && opening)
            {
                archive = opening->session.archive;
                session = opening->session;
                Display(MakeView(std::make_shared<CatalogData>(std::move(preview)), L"", L"", 0, false, {}), false);
            }
        }
    }
    catch (const std::exception &e)
    {
        timer.Stop();
        loading = false;
        if (!nextDirectory.empty())
        {
            nextDirectory.clear();
            RejectDestination();
            list.IsEnabled(true);
            item<controls::CommandBar>(L"Tools").IsEnabled(true);
            item<controls::ProgressBar>(L"Loading").Visibility(ui::Visibility::Collapsed);
            Dialog(Tr(L"Папка"), Wide(e.what()));
            return;
        }
        item<controls::ProgressBar>(L"Loading").Visibility(ui::Visibility::Collapsed);
        item<controls::CommandBar>(L"Tools").IsEnabled(true);
        list.IsEnabled(true);
        if (!opening)
        {
            destination.reset();
            UpdateHistory();
            Dialog(Tr(L"Ошибка"), Wide(e.what()));
            return;
        }
        auto failed = std::move(*opening);
        opening.reset();
        const auto path = failed.session.archive;
        const auto page = failed.session.codePage;
        if (!catalog)
        {
            visible.reset();
            list.ItemsSource(nullptr);
            archive.clear();
            session = {};
            item<controls::Grid>(L"Browser").Visibility(ui::Visibility::Collapsed);
        }
        auto message = Wide(e.what());
        bool locked = false;
        for (auto term : {L"password", L"парол", L"encrypted", L"header error", L"encryption"})
            if (StrStrIW(message.c_str(), term))
                locked = true;
        if (locked)
        {
            std::wstring secret;
            if (AskSecret(root, options, secret))
            {
                Open(path, secret, page, failed.chain, destination ? history[*destination].prefix : L"");
                return;
            }
        }
        destination.reset();
        UpdateHistory();
        if (locked)
        {
            if (!catalog)
                Browse(directory);
            return;
        }
        if (!_wcsicmp(path.extension().c_str(), L".zip") &&
            ConfirmAction(root, options.text(L"RepairZip"), message + L"\n\n" + options.text(L"OfferRepair"),
                          Tr(L"Восстановить ZIP…")))
        {
            Guard([&] {
                Operation job;
                job.options = options;
                job.source = path;
                job.repair = true;
                if (Progress(job))
                    OpenNew(job.published);
            });
        }
        else if (_wcsicmp(path.extension().c_str(), L".zip"))
            Dialog(Tr(L"Не удалось прочитать архив"), message);
        if (!catalog && !loading)
            Browse(directory);
    }
}

void Shell::Enter(bool doubleClick)
{
    const auto i = list.SelectedIndex();
    if (!visible || loading || size_t(i) >= visible->rows.size())
        return;
    const auto &row = visible->rows[i];
    if (Disk())
    {
        auto path = directory / row.name;
        if (row.folder)
            Browse(path);
        else if (IsDroppedArchive(path.wstring()))
        {
            if (doubleClick && !activation::Browse(options.profile))
            {
                Guard([this, path] {
                    auto job = std::make_shared<Operation>();
                    job->options = options;
                    job->source = path;
                    StartTransfer(job);
                });
            }
            else
                OpenNew(path);
        }
        else
            Preview();
        return;
    }
    if (!row.folder)
    {
        Preview();
        return;
    }
    Navigate(visible->prefix + row.name + L"/");
}

void Shell::Navigate(std::wstring prefix)
{
    folder = std::move(prefix);
    reset = true;
    CloseSearch();
    reset = false;
    Refresh();
}
