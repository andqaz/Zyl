// Команда WinUI для пакетного преобразования. Выделенные архивы проходят
// общую очередь последовательно, чтобы не держать несколько распакованных деревьев.
#include "../Desktop/ArchiveDrop.h"
#include "../Progress/Volumes.h"
#include "Activity.h"
#include "Locale.h"
#include "Prompts.h"
#include "Shell.h"

namespace
{
struct PathOrder
{
    bool operator()(const fs::path &left, const fs::path &right) const
    {
        return CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};
using Paths = std::set<fs::path, PathOrder>;

struct ConversionTask
{
    Operation job;
    transfer::Activity activity;
};

fs::path Destination(const fs::path &source, const std::wstring &extension, const Paths &reserved)
{
    auto base = volumes::Base(source);
    auto stem = (base.empty() ? source : base).stem();
    for (unsigned i = 1;; ++i)
    {
        auto filename = stem.wstring();
        if (i > 1)
            filename += L" (" + std::to_wstring(i) + L")";
        auto path = source.parent_path() / (filename + extension);
        if (!reserved.contains(path) && !fs::exists(path))
            return path;
    }
}
} // namespace

void Shell::ConvertBatch()
{
    if (!Disk() || !visible)
        return;
    std::vector<fs::path> inputs;
    Paths volumesSeen;
    for (auto &member : Selection())
    {
        auto path = directory / member;
        if (!IsDroppedArchive(path.wstring()))
            throw std::invalid_argument(Utf8(options.text(L"Invalid") + L"\n" + path.wstring()));
        // Каждая многотомная серия даёт один результат независимо от выделения.
        auto base = volumes::Base(path);
        if (!base.empty())
        {
            if (!volumesSeen.insert(base).second)
                continue;
            path = base.wstring() + L".001";
        }
        inputs.push_back(path);
    }
    if (inputs.empty())
        return;
    auto label = std::wstring(Tr(L"Выбрано: ")) + std::to_wstring(inputs.size()) + L"\n" + directory.wstring() +
                 L"\n\n" + Tr(L"Исходники сохранятся. Новые архивы появятся рядом.") + L"\n" +
                 Tr(L"Результат без пароля. Часть метаданных может быть потеряна.");
    auto answer = AskUser(root, Tr(L"Конвертировать архивы…"), PromptText(label), L"ZIP", L"7z");
    if (answer == controls::ContentDialogResult::None)
        return;
    std::wstring extension = answer == controls::ContentDialogResult::Primary ? L".zip" : L".7z";
    Paths reserved;
    std::vector<std::unique_ptr<ConversionTask>> tasks;
    for (auto &path : inputs)
    {
        auto task = std::make_unique<ConversionTask>();
        auto &job = task->job;
        job.options = options;
        job.create = job.convert = true;
        job.source = path;
        job.output = Destination(path, extension, reserved);
        job.destinationMode = Operation::Destination::Exact;
        reserved.insert(job.output);
        task->activity.Begin(job);
        tasks.push_back(std::move(task));
    }
    std::wstring errors;
    for (auto &task : tasks)
    {
        auto &job = task->job;
        auto &activity = task->activity;
        try
        {
            if (!Progress(job, false, nullptr, &activity))
            {
                if (job.error.empty())
                    activity.Finish(job, transfer::State::Cancelled, 0);
                else
                    errors += job.source.filename().wstring() + L"\n" + job.error + L"\n";
            }
        }
        catch (...)
        {
            activity.Finish(job, transfer::State::Failed, 0);
            errors += job.source.filename().wstring() + L"\n" + winrt::to_message() + L"\n";
        }
        if (std::exchange(closeRequested, false))
        {
            // Не запускаем следующую задачу под отложенным WM_CLOSE.
            // Finish оставляет завершённые карточки без изменений.
            for (auto &pending : tasks)
                pending->activity.Finish(pending->job, transfer::State::Interrupted, 0);
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return;
        }
    }
    Browse(directory);
    if (!errors.empty())
        Dialog(Tr(L"Ошибка операции"), errors);
}
