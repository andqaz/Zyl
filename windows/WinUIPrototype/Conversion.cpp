// Перепаковка одного архива. Рабочее дерево принадлежит операции и удаляется
// при любом штатном выходе. Исходник удерживается только для чтения до публикации.
#include "Conversion.h"
#include "../Desktop/Process.h"
#include "../Progress/resource.h"
#include "Locale.h"
#include "ProtectedOutput.h"
#include <algorithm>
#include <stdexcept>
#include <winrt/base.h>

namespace
{
struct Scratch
{
    fs::path path;
    ~Scratch()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
        if (ec)
            OutputDebugStringW(path.c_str());
    }
};

bool Stopped(const Operation &job)
{
    return WaitForSingleObject(job.cancel.value, 0) != WAIT_TIMEOUT;
}

// Оценка учитывает оба представления данных и округление до кластера.
// Запас на заголовки и несжимаемые данные не заменяет проверку ошибок записи.
void CheckSpace(const fs::path &folder, const std::vector<Entry> &entries, bool direct)
{
    wchar_t volume[MAX_PATH]{};
    DWORD sectors{}, bytes{}, unused{}, total{};
    uint64_t unit = 4096;
    if (GetVolumePathNameW(folder.c_str(), volume, MAX_PATH) &&
        GetDiskFreeSpaceW(volume, &sectors, &bytes, &unused, &total))
        unit = uint64_t(sectors) * bytes;
    uint64_t need = 1 << 20;
    auto add = [&](uint64_t n) {
        if (n > UINT64_MAX - need)
            throw std::overflow_error("Archive size overflow");
        need += n;
    };
    for (auto &e : entries)
    {
        if (!direct)
            add(unit);
        add(256 + e.name.size() * 4);
        if (!e.folder)
        {
            if (!direct)
                add(e.size);
            add(e.size);
            add(e.size / 32);
        }
    }
    auto available = fs::space(folder).available;
    if (available < need)
        throw std::runtime_error(
            Utf8(std::wstring(Tr(L"Недостаточно места")) + L" · " + LocalSize(available) + L" < " + LocalSize(need)));
}

void ValidateTree(const fs::path &root, const Operation &job)
{
    for (auto &entry : fs::recursive_directory_iterator(root))
    {
        if (Stopped(job))
            return;
        auto flags = GetFileAttributesW(entry.path().c_str());
        if (flags == INVALID_FILE_ATTRIBUTES)
            winrt::throw_last_error();
        if (flags & FILE_ATTRIBUTE_REPARSE_POINT)
            throw std::runtime_error(Utf8(entry.path().wstring()));
    }
}

// Явные и неявные каталоги разных форматов могут отличаться. Сверяем все
// файлы и пустые папки. Родитель непустой папки может отсутствовать в ZIP.
void CompareCatalogs(std::vector<Entry> &before, std::vector<Entry> after)
{
    auto normalize = [](std::vector<Entry> &items) {
        for (auto &e : items)
        {
            std::replace(e.name.begin(), e.name.end(), L'\\', L'/');
            if (e.name.starts_with(L"./"))
                e.name.erase(0, 2);
            if (e.folder)
            {
                e.size = 0;
                if (!e.name.ends_with(L'/'))
                    e.name += L'/';
            }
        }
        std::sort(items.begin(), items.end(), [](auto &a, auto &b) { return a.name < b.name; });
        size_t kept = 0;
        for (size_t i = 0; i < items.size(); ++i)
        {
            auto &item = items[i];
            if (item.folder && (item.name == L"/" || item.name == L"./" ||
                                (i + 1 < items.size() && items[i + 1].name.starts_with(item.name))))
                continue;
            if (kept != i)
                items[kept] = std::move(item);
            ++kept;
        }
        items.resize(kept);
    };
    normalize(before);
    normalize(after);
    if (!std::equal(before.begin(), before.end(), after.begin(), after.end(),
                    [](auto &a, auto &b) { return a.folder == b.folder && a.name == b.name && a.size == b.size; }))
        throw std::runtime_error(Utf8(Tr(L"Содержимое архивов не совпадает.")));
}

enum class Phase
{
    Extract,
    Pack,
    Direct
};

// Возвращаем false только до начала кодирования. Ошибки CRC, ввода-вывода
// и проверки результата не запускают повторную распаковку.
bool RunPhase(HWND owner, Operation &job, const std::vector<std::wstring> &args, Phase phase)
{
    bool fallback = false;
    auto observe = [&](const std::string &line) {
        if (line == "ZYL_REPACK_FALLBACK")
            fallback = true;
        if (!job.currentFile)
            return;
        if (line.starts_with("CURRENT "))
            job.currentFile(Wide(line.substr(8)));
        else if (line.starts_with("+ ") || line.starts_with("- "))
            job.currentFile(Wide(line.substr(2)));
    };
    const auto range = phase == Phase::Direct    ? ProgressRange{0, 95}
                       : phase == Phase::Extract ? ProgressRange{0, 45}
                                                 : ProgressRange{45, 95};
    auto result = RunCore(owner, job.job.value, job.cancel.value, job.options.home / L"zyl.exe", args,
                          phase == Phase::Extract ? job.password : L"", {}, observe, range);
    if (phase == Phase::Direct && fallback && result.code && !Stopped(job))
        return false;
    if (result.code && !Stopped(job))
        throw std::runtime_error(result.diagnostics.empty() ? "Zyl (" + std::to_string(result.code) + ")"
                                                            : result.diagnostics);
    return true;
}

// Короткие расширения TAR соответствуют форматам декодера ядра.
bool CompressedTar(const fs::path &source)
{
    const auto name = source.filename().wstring();
    for (std::wstring_view suffix : {L".tar.gz", L".tgz", L".tar.gzip", L".tar.bz2", L".tbz", L".tbz2", L".tar.xz", L".txz", L".tar.zst", L".tar.lz4"})
        if (name.size() >= suffix.size() && !_wcsicmp(name.c_str() + name.size() - suffix.size(), suffix.data()))
            return true;
    return false;
}

// Ограничения повторно проверяются ядром по фактическому каталогу.
bool CanRepack(const Operation &job, const std::vector<Entry> &entries)
{
    if (!job.password.empty() || job.codePage || job.options.packThreads || job.options.extractThreads ||
        entries.size() > 131072)
        return false;
    const bool seven = job.output.extension() == L".7z";
    const auto ext = job.source.extension();
    const bool compressed = CompressedTar(job.source);
    if (!compressed && _wcsicmp(ext.c_str(), L".zip") && _wcsicmp(ext.c_str(), L".tar") &&
        _wcsicmp(ext.c_str(), L".rar") && _wcsicmp(ext.c_str(), L".7z"))
        return false;
    if (seven && job.options.level != 0)
        return false;
    uint64_t total = 0;
    for (auto &entry : entries)
    {
        if (entry.size > UINT64_MAX - total)
            return false;
        total += entry.size;
    }
    return !seven || total != 0;
}
} // namespace

void RepackArchive(HWND owner, Operation &job)
{
    bool reading = true;
    try
    {
        const auto ext = job.output.extension();
        if ((ext != L".zip" && ext != L".7z") || !job.output.is_absolute() || fs::exists(job.output))
            throw std::runtime_error(Utf8(job.options.text(L"ArchiveDestinationConflict")));
        Handle lock(CreateFileW(job.source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr));
        if (lock.value == INVALID_HANDLE_VALUE)
            winrt::throw_last_error();
        auto entries = Catalog(job.options, job.source, job.password, job.codePage, nullptr, job.job.value);
        if (Stopped(job))
            return;
        if (job.password.empty() && std::any_of(entries.begin(), entries.end(), [](auto &e) { return e.encrypted; }))
        {
            job.needsPassword = true;
            return;
        }
        bool fallback = false;
        Scratch stage{protected_output::WorkspaceFor(job.output.parent_path(), fallback)};
        const auto unpacked = stage.path / L"input", candidate = stage.path / (L"output" + ext.wstring());
        bool direct = CanRepack(job, entries);
        if (direct)
        {
            const auto input = job.source.extension();
            const bool zip = !_wcsicmp(input.c_str(), L".zip");
            const bool tar = !_wcsicmp(input.c_str(), L".tar");
            // Для последовательного источника SDK может запросить последнюю запись первой.
            CheckSpace(stage.path, entries, zip || tar || ext == L".zip");
            const auto command = zip ? L"repack-zip" : tar ? L"repack-tar" : L"repack-stream";
            std::vector<std::wstring> args{command, job.source, candidate, std::to_wstring(1 + 4 * job.options.level)};
            if (!zip)
                args.push_back(std::to_wstring(entries.size()));
            direct = RunPhase(owner, job, args, Phase::Direct);
            if (Stopped(job))
                return;
        }
        if (!direct)
        {
            CheckSpace(stage.path, entries, false);
            RunPhase(owner, job,
                     {L"extract", L"-progress-files", L"-progress", L"-j", std::to_wstring(job.options.extractThreads),
                      L"-cp", std::to_wstring(job.codePage), L"--", job.source, unpacked},
                     Phase::Extract);
            if (Stopped(job))
                return;
            reading = false;
            ValidateTree(unpacked, job);
            if (Stopped(job))
                return;
            RunPhase(owner, job,
                     {L"pack", L"-progress-files", L"-progress", L"-verify", L"-j",
                      std::to_wstring(job.options.packThreads), L"-level", std::to_wstring(1 + 4 * job.options.level),
                      L"--", unpacked, candidate},
                     Phase::Pack);
            if (Stopped(job))
                return;
        }
        reading = false;
        PostMessageW(owner, WM_ZYL_PROGRESS, 96, 0);
        CompareCatalogs(entries, Catalog(job.options, candidate, L"", 0, nullptr, job.job.value));
        if (Stopped(job))
            return;
        // Удаление большого дерева может занимать секунды. До его завершения
        // результат ещё не опубликован и отмена не оставит готовую копию.
        if (!direct)
            fs::remove_all(unpacked);
        if (Stopped(job))
            return;
        if (fs::exists(job.output))
            throw std::runtime_error(Utf8(job.options.text(L"ArchiveDestinationConflict")));
        if (fallback && fs::file_size(candidate) > fs::space(job.output.parent_path()).available)
            throw std::runtime_error(Utf8(Tr(L"Недостаточно места")));
        protected_output::Move(job, candidate, job.output, false, fallback);
        job.published = job.output;
    }
    catch (...)
    {
        if (Stopped(job))
            return;
        job.error = winrt::to_message();
        job.needsPassword = reading && job.password.empty() && PasswordError(job.error);
    }
}
