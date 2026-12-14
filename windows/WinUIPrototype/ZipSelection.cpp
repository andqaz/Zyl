// Пакетное чтение коротких файлов ZIP в рабочую папку WinUI.
// Один экземпляр SDK обслуживает всю выборку. Имена из SDK используются
// только для сопоставления с проверенным планом, никогда для создания файлов.
#include "Common/MyInitGuid.h"
#include "../SingleStream/CodecStreams.h"
#include "../Desktop/ZipSelection.h"
#include "ZipSelectionInput.h"
#include <algorithm>
#include <bit>
#include <memory>
#include <span>
#include <thread>
#include <unordered_map>

namespace
{
// Долгие операции остаются в дочерних процессах с поддержкой паузы.
constexpr uint64_t maxBatchBytes = 16 << 20;
constexpr size_t maxBatchFiles = 1024;
constexpr unsigned maxEntries = 32768;

struct Property : PROPVARIANT
{
    Property(IInArchive *archive, UInt32 index, PROPID key) : PROPVARIANT{}
    {
        if (archive->GetProperty(index, key, this) != S_OK)
            vt = VT_EMPTY;
    }
    ~Property() { PropVariantClear(this); }
    Property(const Property &) = delete;
};

struct Library
{
    HMODULE handle;
    ~Library()
    {
        if (handle)
            FreeLibrary(handle);
    }
};

using Batch = std::vector<std::pair<UInt32, const SelectionItem *>>;

bool Match(IInArchive *archive, const std::vector<const SelectionItem *> &files, Batch &batch, HANDLE cancel)
{
    UInt32 count{};
    if (archive->GetNumberOfItems(&count) != S_OK || count > maxEntries)
        return false;
    std::unordered_map<std::wstring_view, const SelectionItem *> wanted;
    for (auto item : files)
        wanted.emplace(item->entry.name, item);
    for (UInt32 i = 0; i < count; ++i)
    {
        if (i % 128 == 0 && WaitForSingleObject(cancel, 0) != WAIT_TIMEOUT)
            throw std::runtime_error("Cancelled");
        Property path(archive, i, kpidPath);
        if (path.vt != VT_BSTR || !path.bstrVal)
            return false;
        std::wstring name(path.bstrVal, SysStringLen(path.bstrVal));
        std::replace(name.begin(), name.end(), L'\\', L'/');
        auto it = wanted.find(name);
        if (it == wanted.end())
            continue;
        auto item = it->second;
        if (!item)
            return false;
        Property size(archive, i, kpidSize), directory(archive, i, kpidIsDir), method(archive, i, kpidMethod);
        if (directory.vt != VT_BOOL || directory.boolVal || size.vt != VT_UI8 || size.uhVal.QuadPart != item->entry.size ||
            method.vt != VT_BSTR || !method.bstrVal ||
            (wcscmp(method.bstrVal, L"Deflate") && wcscmp(method.bstrVal, L"Store")))
            return false;
        batch.emplace_back(i, item);
        it->second = nullptr;
    }
    return batch.size() == files.size();
}
// Для небольших пакетов проверяем CRC до выдачи данных писателям.
// Декодер не может увеличить буфер сверх размера, объявленного в каталоге.
class BoundedOutput final : public ISequentialOutStream, public CMyUnknownImp
{
    Z7_COM_UNKNOWN_IMP_1(ISequentialOutStream)
    std::span<BYTE> remaining;

  public:
    explicit BoundedOutput(std::span<BYTE> bytes) : remaining(bytes) {}

    bool Complete() const noexcept { return remaining.empty(); }

    STDMETHOD(Write)(const void *src, UInt32 n, UInt32 *done) noexcept override
    {
        if (done)
            *done = 0;
        if (n > remaining.size())
            return E_FAIL;
        if (n)
        {
            memcpy(remaining.data(), src, n);
            remaining = remaining.subspan(n);
        }
        if (done)
            *done = n;
        return S_OK;
    }
};

HANDLE CreateOutput(const fs::path &path, bool sequential = false)
{
    // При записи готовой порции длина известна. Потоковый путь дополнительно сверяет размер по дескриптору.
    HANDLE file = CreateFileW(path.c_str(), sequential ? FILE_WRITE_DATA : GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              sequential ? FILE_FLAG_SEQUENTIAL_SCAN : FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        throw std::system_error(GetLastError(), std::system_category());
    return file;
}

struct PendingFile
{
    const SelectionItem *item;
    std::span<const BYTE> bytes;
};

unsigned WriterCount(const Options &options)
{
    constexpr unsigned maxWriters = 4;
    if (options.extractThreads > 0)
        return std::min<unsigned>(options.extractThreads, maxWriters);

    // Учитываем доступные процессу ядра даже при ограничении через маску CPU.
    DWORD_PTR allowed{}, system{};
    const unsigned cpus = GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system)
                              ? unsigned(std::popcount(allowed))
                              : std::thread::hardware_concurrency();
    return std::clamp(cpus, 1u, maxWriters);
}

void WriteBatch(const std::vector<PendingFile> &batch, Operation &op,
                const fs::path &stage, const std::function<void(uint64_t)> &progress)
{
    const auto workers = WriterCount(op.options);
    // При малом числе писателей крупные серии лучше работают с подсказкой
    // последовательной записи. Для коротких серий оставляем обычное открытие.
    constexpr size_t sequentialThreshold = 128;
    const bool sequential = batch.size() >= sequentialThreshold && workers <= 2;
    std::atomic<size_t> next{};
    auto write = [&] {
        for (;;)
        {
            size_t i = next.fetch_add(1);
            if (i >= batch.size())
                return;
            if (WaitForSingleObject(op.cancel.value, 0) != WAIT_TIMEOUT)
                throw std::runtime_error("Cancelled");
            auto &item = *batch[i].item;
            if (op.currentFile)
                op.currentFile(item.entry.name);
            Handle file(CreateOutput(stage / item.relative, sequential));
            auto bytes = batch[i].bytes;
            DWORD written{};
            if (!bytes.empty() && !WriteFile(file.value, bytes.data(), DWORD(bytes.size()), &written, nullptr))
                throw std::system_error(GetLastError(), std::system_category());
            if (written != bytes.size())
                throw std::runtime_error(Utf8(op.options.text(L"SelectionReadError")));
            progress(written);
        }
    };
    std::vector<std::future<void>> tasks;
    for (unsigned i = 1; i < workers && i < batch.size(); ++i)
        tasks.push_back(std::async(std::launch::async, write));
    write();
    for (auto &task : tasks)
        task.get();
}
} // namespace

bool TryZipSelection(HANDLE snapshot, Operation &op, const fs::path &stage,
                     const std::vector<const SelectionItem *> &files, const std::function<void(uint64_t)> &progress)
{
    if (files.empty() || files.size() > maxBatchFiles || !op.password.empty() ||
        (op.codePage && op.codePage != CP_UTF8) || _wcsicmp(op.source.extension().c_str(), L".zip") ||
        op.archiveSize > (64ull << 20))
        return false;
    uint64_t remaining = maxBatchBytes;
    for (auto item : files)
    {
        if (item->entry.encrypted || item->entry.size > remaining)
            return false;
        remaining -= item->entry.size;
    }

    Library library{LoadLibraryExW((op.options.home / L"7z.dll").c_str(), nullptr,
                                   LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)};
    if (!library.handle)
        return false;
    using Factory = HRESULT(WINAPI *)(const GUID *, const GUID *, void **);
    auto create = reinterpret_cast<Factory>(GetProcAddress(library.handle, "CreateObject"));
    constexpr GUID zip = {0x23170f69, 0x40c1, 0x278a, {0x10, 0, 0, 1, 0x10, 1, 0, 0}};
    // Для крупных выборок с несколькими писателями оставляем прямой ввод:
    // копия ZIP в памяти увеличивала время всей операции на внешнем SSD.
    constexpr size_t smallSelection = 256;
    CMyComPtr<IInStream> input;
    if (files.size() <= smallSelection || WriterCount(op.options) <= 2)
        input = selection::ZipInput::Open(snapshot, files.size());
    else
        input = new FileInput(snapshot);
    CMyComPtr<IInArchive> archive;
    const UInt64 offset = 0;
    Batch batch;
    if (!create || create(&zip, &IID_IInArchive, reinterpret_cast<void **>(&archive)) != S_OK ||
        archive->Open(input, &offset, nullptr) != S_OK || !Match(archive, files, batch, op.cancel.value))
        return false;

    constexpr size_t minParallelFiles = 12;
    constexpr uint64_t maxBuffer = 2 << 20;
    const bool parallel = batch.size() >= minParallelFiles && op.options.extractThreads != 1;
    uint64_t bufferedBytes{};
    if (parallel)
        for (const auto &file : batch)
            if (file.second->entry.size <= maxBuffer)
                bufferedBytes += file.second->entry.size;
    const auto capacity = size_t(std::min(maxBuffer, bufferedBytes));
    auto storage = std::make_unique_for_overwrite<BYTE[]>(capacity);
    std::span<BYTE> available(storage.get(), capacity);
    std::vector<PendingFile> pending;
    auto flush = [&] {
        if (pending.empty())
            return;
        // До возврата всех писателей нельзя переиспользовать их участки буфера.
        WriteBatch(pending, op, stage, progress);
        pending.clear();
        available = {storage.get(), capacity};
    };
    for (auto [index, item] : batch)
    {
        if (WaitForSingleObject(op.cancel.value, 0) != WAIT_TIMEOUT)
            throw std::runtime_error("Cancelled");
        Handle file;
        CMyComPtr<ISequentialOutStream> output;
        BoundedOutput *buffer = nullptr;
        const auto size = size_t(item->entry.size);
        if (size > available.size())
            flush();
        if (parallel && size <= capacity)
        {
            auto bytes = available.first(size);
            available = available.subspan(size);
            pending.push_back({item, bytes});
            buffer = new BoundedOutput(bytes);
            output = buffer;
        }
        else
        {
            if (op.currentFile)
                op.currentFile(item->entry.name);
            file.value = CreateOutput(stage / item->relative);
            output = new FileOutput(file.value);
        }
        auto callback = new ExtractOne(output, index);
        CMyComPtr<IArchiveExtractCallback> owner = callback;
        LARGE_INTEGER written{};
        if (archive->Extract(&index, 1, 0, owner) != S_OK || callback->result != NArchive::NExtract::NOperationResult::kOK ||
            (buffer ? !buffer->Complete()
                    : !GetFileSizeEx(file.value, &written) || uint64_t(written.QuadPart) != item->entry.size))
            throw std::runtime_error(Utf8(item->entry.name + L"\n" + op.options.text(L"SelectionReadError")));
        if (!buffer)
            progress(item->entry.size);
    }
    flush();
    return true;
}
