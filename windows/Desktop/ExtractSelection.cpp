// Извлекает выделенные записи в рабочую папку на целевом томе. Проверенные файлы и папки
// публикуются переименованием, так что отмена декодирования не оставляет частичных результатов.
#ifdef ZYL_WINUI
#include "../WinUIPrototype/ProtectedOutput.h"
#endif
#include "ExtractSelection.h"
#include "ZipSelection.h"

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
using Item = SelectionItem;

bool Stopped(const Operation &op)
{
    return WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0;
}

struct Counter
{
    // Только этот потокобезопасный канал уведомлений связывает счётчик с окном прогресса.
    HWND window;
    // Сумма размеров выбранных файлов и число уже записанных байтов.
    uint64_t total, done{};
    // Последний отправленный процент. Минус один позволяет показать и начальный ноль.
    int previous{-1};
    // Сумма и последний отправленный процент обновляются под одним замком.
    std::mutex mutex;

    void Add(uint64_t bytes)
    {
        // Работники не должны отправить более старый процент вслед за новым.
        std::lock_guard guard(mutex);
        done += bytes;
        // Размеры пустых файлов не увеличивают знаменатель.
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
    // CREATE_NEW сохраняет гарантию отдельного назначения для каждой записи.
    Handle file(CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (file.value == INVALID_HANDLE_VALUE)
        throw std::system_error(GetLastError(), std::system_category());
    // Декодер отдаёт байты одной записи по мере чтения.
    const bool useCore = !item.entry.encrypted;
    winrt::com_ptr<IStream> stream;
    winrt::check_hresult(
        CreateEntryStream(op.options.home / (useCore ? L"zyl.exe" : L"7z.exe"), op.source, item.entry, op.password, stream.put(), &op));
    // Рабочий буфер принадлежит одному декодеру и переиспользуется между чтениями.
    std::vector<BYTE> buffer(128 * 1024);
    for (;;)
    {
        if (Stopped(op))
            return;
        // Фактическое число прочитанных байтов, в том числе при последнем Read.
        ULONG n{};
        // S_FALSE означает конец потока и может сопровождаться последней порцией данных.
        auto hr = stream->Read(buffer.data(), (ULONG)buffer.size(), &n);
        if (FAILED(hr))
            throw std::runtime_error(Utf8(item.entry.name + L"\n" + op.options.text(L"SelectionReadError")));
        if (n)
        {
            // Прогресс учитывает только полностью записанную порцию.
            DWORD written;
            if (!WriteFile(file.value, buffer.data(), n, &written, nullptr) || written != n)
                throw std::system_error(GetLastError(), std::system_category());
            progress.Add(n);
        }
        if (hr == S_FALSE)
            break;
    }
}

void DecodeStreams(Operation &op, const fs::path &stage, const std::vector<const Item *> &files, Counter &progress)
{
    // Явный лимит пользователя имеет приоритет над выбором по числу аппаратных потоков.
    size_t workers = op.options.extractThreads ? op.options.extractThreads
                                               : std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    // Следующий индекс выдаётся ровно одному работнику.
    std::atomic<size_t> next{};
    // Первая ошибка останавливает выдачу новых файлов остальным декодерам.
    std::atomic<bool> failed{};
    // Исключения декодеров возвращаются вызывающему потоку через get().
    std::vector<std::future<void>> work;
    // Число одновременно запущенных задач ограничивается числом выбранных файлов.
    for (size_t i = 0; i < std::min(workers, files.size()); ++i)
        work.push_back(std::async(std::launch::async, [&] {
            try
            {
                while (!failed && !Stopped(op))
                {
                    // Каждый индекс соответствует одному выходному файлу и одному писателю.
                    auto index = next.fetch_add(1);
                    if (index >= files.size())
                        break;
                    // Элемент плана остаётся жив до завершения всех futures.
                    auto &item = *files[index];
                    if (op.currentFile) op.currentFile(item.entry.name);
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
}

void Extract(HWND window, Operation &op, const std::vector<Item> &items, fs::file_time_type stamp)
{
    if (op.password.empty() && std::any_of(items.begin(), items.end(), [](auto &i) { return i.entry.encrypted; }))
    {
        op.needsPassword = true;
        return;
    }
    // Запрещаем запись и переименование архива, пока работники читают один и тот же снимок каталога.
    Handle snapshot(CreateFileW(op.source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    if (snapshot.value == INVALID_HANDLE_VALUE || fs::last_write_time(op.source) != stamp)
        throw std::runtime_error(Utf8(op.options.text(L"UpdateLocked")));
    // Папки создаются заранее. В очередь декодирования попадают только файлы.
    std::vector<const Item *> files;
    // Все работники сообщают байты одному счётчику.
    Counter progress{window, 0};
    for (auto &item : items)
    {
        if (!item.entry.folder)
        {
            files.push_back(&item);
            progress.total += item.entry.size;
        }
    }
    // Рабочее дерево находится на томе назначения, чтобы публикация обходилась переименованием.
    bool fallback = false;
#ifdef ZYL_WINUI
    auto stage = protected_output::WorkspaceFor(op.output, fallback);
#else
    auto stage = Workspace(op.output);
#endif
    try
    {
        fs::path previous;
        for (auto &item : items)
        {
            if (Stopped(op))
                break;
            auto dir = item.entry.folder ? item.relative : item.relative.parent_path();
            if (!dir.empty() && dir != previous)
            {
                fs::create_directories(stage / dir);
                previous = std::move(dir);
            }
        }
#ifdef ZYL_WINUI
        if (!TryZipSelection(snapshot.value, op, stage, files, [&](uint64_t n) { progress.Add(n); }))
#endif
            DecodeStreams(op, stage, files, progress);
        if (Stopped(op))
            throw std::runtime_error("Cancelled");
        PublishExtracted(window, op, stage, op.output, true, fallback);
    }
    catch (...)
    {
        fs::remove_all(stage);
        throw;
    }
    fs::remove_all(stage);
}
std::vector<Item> SelectedItems(const Options &options, const std::vector<Entry> &catalog,
                                const std::wstring &folder, const std::vector<std::wstring> &selected)
{
    // wanted хранит выбор пользователя, found подтверждает наличие записей, unique исключает повторный путь назначения.
    std::set<std::wstring> wanted, found, unique;
    for (auto &name : selected)
        wanted.insert(MemberPath(name));
    // План фиксируется до запуска фоновой распаковки.
    std::vector<Item> items;
    for (auto entry : catalog)
    {
        // Нормализуем копию имени: исходный каталог остаётся пригодным для навигации.
        auto &name = entry.name;
        std::replace(name.begin(), name.end(), L'\\', L'/');
        while (!name.empty() && name.back() == L'/')
            name.pop_back();
        if (!name.starts_with(folder) || name.size() <= folder.size())
            continue;
        // Выделенная папка включает все дочерние записи, в том числе на нескольких уровнях.
        bool match = false;
        // Ищем не только точное имя, но и любой выбранный родительский каталог.
        for (auto part = name; !part.empty();)
        {
            if (wanted.contains(part))
            {
                match = true;
                found.insert(part);
            }
            // Поднимаемся на один уровень и проверяем, была ли выбрана родительская папка.
            auto slash = part.rfind(L'/');
            if (slash == part.npos)
                break;
            part.resize(slash);
        }
        if (!match)
            continue;
        MemberPath(name);
        // Отбрасываем префикс открытой папки после проверки полного имени.
        auto relative = MemberPath(name.substr(folder.size()));
        if (!unique.insert(relative).second)
            throw std::runtime_error(Utf8(options.text(L"Invalid")));
        items.push_back({std::move(entry), relative});
    }
    if (items.empty() || found != wanted)
        throw std::runtime_error(Utf8(options.text(L"Invalid")));
    return items;
}
} // namespace

std::shared_ptr<Operation> PlanSelection(const Options &options, const Session &session,
                                         const std::vector<Entry> &catalog, const std::wstring &folder,
                                         const std::vector<std::wstring> &selected, const fs::path &destination)
{
    auto items = SelectedItems(options, catalog, folder, selected);
    // Набор выбранных записей и настройки остаются доступны после закрытия меню.
    auto op = std::make_shared<Operation>();
    op->source = session.archive;
    op->output = destination;
    op->password = session.password;
    op->options = options;
#ifdef ZYL_WINUI
    op->archiveStamp = session.stamp;
    op->archiveSize = session.size;
    op->codePage = session.codePage;
    op->folder = folder;
    op->selected = selected;
#endif
    op->extractSelection = [items = std::move(items), stamp = session.stamp](HWND window, Operation &op) {
        Extract(window, op, items, stamp);
    };
    return op;
}

#ifdef ZYL_WINUI
void RetrySelection(HWND window, Operation &op)
{
    // Удерживаем один снимок от чтения каталога до завершения публикации.
    Handle lock(CreateFileW(op.source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    if (lock.value == INVALID_HANDLE_VALUE)
        throw std::system_error(GetLastError(), std::system_category());
    if (fs::last_write_time(op.source) != op.archiveStamp || fs::file_size(op.source) != op.archiveSize)
        throw std::runtime_error(Utf8(op.options.text(L"UpdateLocked")));

    std::vector<Item> items;
    {
        auto catalog = Catalog(op.options, op.source, op.password, op.codePage, nullptr, op.job.value);
        if (Stopped(op))
            return;
        items = SelectedItems(op.options, catalog, op.folder, op.selected);
    }
    Extract(window, op, items, op.archiveStamp);
}
#endif
