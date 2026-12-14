// Чтение папок Windows для общего виртуального списка Zyl.
// Даты и размеры приходят с перечислением, без открытия каждого файла.
#include "Locale.h"
#include "Shell.h"
#include "WorkerApartment.h"

namespace
{
std::vector<Entry> ScanFolder(const fs::path &path, std::stop_token stop)
{
    std::vector<Entry> files;
    WIN32_FIND_DATAW data{};
    auto handle = FindFirstFileExW((path / L"*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                   FIND_FIRST_EX_LARGE_FETCH);
    if (handle == INVALID_HANDLE_VALUE)
    {
        auto code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND)
            return files;
        throw std::runtime_error(
            Utf8(path.wstring() + L"\n" + std::wstring(winrt::hresult_error(HRESULT_FROM_WIN32(code)).message())));
    }
    struct Search
    {
        HANDLE handle;
        ~Search()
        {
            FindClose(handle);
        }
    } search{handle};
    do
    {
        if (stop.stop_requested())
            return {};
        if (data.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))
            continue;
        std::wstring_view name = data.cFileName;
        if (name == L"." || name == L"..")
            continue;
        FILETIME local{};
        SYSTEMTIME date{};
        FileTimeToLocalFileTime(&data.ftLastWriteTime, &local);
        FileTimeToSystemTime(&local, &date);
        files.push_back({data.cFileName, (uint64_t(data.nFileSizeHigh) << 32) | data.nFileSizeLow,
                         bool(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY), false, 0,
                         date.wYear * 10000u + date.wMonth * 100u + date.wDay});
    } while (FindNextFileW(handle, &data));
    if (GetLastError() != ERROR_NO_MORE_FILES)
        throw std::runtime_error(Utf8(path.wstring()));
    return files;
}
} // namespace

void Shell::Browse(fs::path path)
{
    if (loading || packing || path.empty())
        return;
    worker.request_stop();
    nextDirectory = fs::absolute(path).lexically_normal();
    loading = true;
    UpdateHistory();
    first = {};
    item<controls::CommandBar>(L"Tools").IsEnabled(false);
    list.IsEnabled(false);
    item<controls::ProgressBar>(L"Loading").Visibility(ui::Visibility::Visible);
    std::packaged_task<std::shared_ptr<ViewData>(std::stop_token)> task(
        [dir = nextDirectory, sort = column, desc = reverse](std::stop_token stop) {
            WorkerApartment apartment;
            auto data = std::make_shared<CatalogData>(ScanFolder(dir, stop), stop);
            auto rows = data->index.rows(data->entries, L"", L"", sort, desc, stop);
            return std::make_shared<ViewData>(ViewData{data, std::move(rows), {}});
        });
    result = task.get_future();
    worker = std::jthread(std::move(task));
    timer.Start();
}

void Shell::DiskHeader()
{
    item<controls::Button>(L"Up").IsEnabled(true);
    auto parts = winrt::single_threaded_vector<Object>();
    crumbs = {directory.root_path()};
    parts.Append(winrt::box_value(hstring(crumbs.front().wstring())));
    for (auto &part : directory.relative_path())
    {
        if (part.empty())
            continue;
        crumbs.push_back(crumbs.back() / part);
        parts.Append(winrt::box_value(hstring(part.wstring())));
    }
    item<controls::BreadcrumbBar>(L"Path").ItemsSource(parts);
    item<controls::TextBlock>(L"Size").Text(L"");
    controls::ToolTipService::SetToolTip(item<controls::Border>(L"Address"),
                                         winrt::box_value(hstring(directory.wstring())));
}