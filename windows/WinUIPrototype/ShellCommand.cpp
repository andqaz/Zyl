// Принимает команды расширения Проводника и передаёт их общему диалогу WinUI.
// Снимок множественного выделения читается до запуска фоновой операции.
#include <windows.h>

#include "../../shared/formats.h"
#include "../Progress/ShellSelection.h"
#include "Locale.h"
#include "Prompts.h"
#include "Shell.h"

#include "../Progress/resource.h"
#include "QuickTask.h"
#include <commctrl.h>
#include "WorkerApartment.h"

void QuickTask::Prepare(const std::vector<std::wstring> &args)
{
    const auto &verb = args.at(0);
    if (verb == L"create-selection" && args.size() == 3)
    {
        job.create = true;
        job.selected = ReadShellSelection(args[1], args[2]);
        job.source = job.selected.at(0);
        auto parent = job.source.parent_path();
        auto name = parent.filename().wstring();
        if (name.empty())
            name = job.options.text(L"ArchiveBaseName");
        job.output = parent / (name + L"." + zylDefaultFormat(job.options.format)->ext);
    }
    else
    {
        job.source = fs::absolute(args.at(1));
        if (!fs::exists(job.source))
            throw std::runtime_error(Utf8(job.source.wstring()));
        if (verb == L"sfx" && !_wcsicmp(job.source.extension().c_str(), L".zip"))
        {
            sfx = true;
            return;
        }
        job.create = verb == L"create";
        job.test = verb == L"test";
        job.repair = verb == L"repair";
        if (!job.create && !job.test && !job.repair && verb != L"extract")
            throw std::invalid_argument(Utf8(verb));
        if (args.size() == 3)
            job.output = fs::absolute(args[2]);
    }
}
QuickTask::QuickTask(const std::vector<std::wstring> &args, const Options &options)
{
    job.options = options;
    try
    {
        Prepare(args);
        if (sfx || job.test || job.repair)
            return;
        activity.Begin(job);
        InitJob(job);
        receiver = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
        winrt::check_bool(receiver != nullptr);
        winrt::check_bool(SetWindowSubclass(
            receiver,
            [](HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) -> LRESULT {
                if (msg != WM_ZYL_PROGRESS)
                    return DefSubclassProc(h, msg, wp, lp);
                auto &value = reinterpret_cast<QuickTask *>(data)->percent;
                value = std::max(value, std::clamp(int(wp), 0, 99));
                return 0;
            },
            1, reinterpret_cast<DWORD_PTR>(this)));
        job.currentFile = [this](std::wstring_view name) {
            std::lock_guard guard(lock);
            file = name;
        };
        job.resolveConflict = [this](ConflictPrompt &prompt) {
            awaitingChoice = true;
            while (WaitForSingleObject(job.cancel.value, 0) == WAIT_TIMEOUT)
            {
                if (resolver.wait_for(std::chrono::milliseconds(25)) == std::future_status::ready)
                {
                    resolver.get()(prompt);
                    return;
                }
            }
        };
        if (slots.acquire())
            Start();
    }
    catch (...)
    {
        job.error = winrt::to_message();
    }
}
void QuickTask::Start()
{
    start = std::chrono::steady_clock::now();
    work = std::async(std::launch::async, [this] {
        try
        {
            WorkerApartment apartment;
            Execute(receiver, job);
            finishedAt = std::chrono::steady_clock::now();
        }
        catch (...)
        {
            job.error = winrt::to_message();
        }
    });
}
bool QuickTask::Finished()
{
    if (!job.cancel.value || (!work.valid() && !job.error.empty()))
        return false;
    const bool completed = work.valid() && work.wait_for(std::chrono::milliseconds(190)) == std::future_status::ready;
    if (completed && WaitForSingleObject(job.cancel.value, 0) == WAIT_OBJECT_0)
    {
        activity.Finish(
            job, transfer::State::Cancelled,
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
        return true;
    }
    if (awaitingChoice || (completed && (!job.error.empty() || job.needsPassword || job.published.empty())))
        return false;
    return NotifyTransfer(completed);
}
void QuickTask::ReportResult()
{
    finishedAt = std::chrono::steady_clock::now();
    activity.Finish(job, transfer::State::Done,
                    std::chrono::duration_cast<std::chrono::milliseconds>(finishedAt - start).count());
    NotifyTransfer(true);
}
void QuickTask::Attach(std::function<void(ConflictPrompt &)> resolve)
{
    attach.set_value(std::move(resolve));
}
std::wstring QuickTask::CurrentFile()
{
    std::lock_guard guard(lock);
    return std::exchange(file, {});
}
QuickTask::~QuickTask()
{
    if (work.valid() && work.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
    {
        SetEvent(job.cancel.value);
        OperationQueue::freeze(job.job.value, false);
        TerminateJobObject(job.job.value, ERROR_CANCELLED);
        work.wait();
    }
    if (receiver)
        DestroyWindow(receiver);
}

void Shell::RunCommand(QuickTask &task)
{
    try
    {
        if (task.sfx)
            ConvertSfx(task.job.source, true);
        else if (!task.work.valid() && !task.job.error.empty())
            AskUser(root, Tr(L"Ошибка операции"), PromptText(task.job.error));
        else
        {
            if (task.start == std::chrono::steady_clock::time_point{})
                task.start = std::chrono::steady_clock::now();
            if (Progress(task.job, false, &task) && !task.job.test && !task.job.repair)
                task.ReportResult();
        }
    }
    catch (...)
    {
        AskUser(root, Tr(L"Ошибка операции"), PromptText(winrt::to_message()));
    }
}
