// Выполняет сжатие и распаковку в рабочем потоке. ContentDialog остаётся
// открытым до завершения обработки и очистки временных файлов ядром.
#include "../Desktop/Process.h"
#include "../Progress/ExtractMerge.h"
#include "../Progress/Volumes.h"
#include "../Progress/resource.h"
#include "Locale.h"
#include "Prompts.h"
#include "SelfExtract.h"
#include "Shell.h"
#include <commctrl.h>
#include <mutex>

#include "../Progress/OperationQueue.h"
#include "CommandPage.h"
#include "ConflictView.h"
#include "Conversion.h"
#include "QuickTask.h"
#include "TransferStack.h"
#include "TransferView.h"
#include "WorkerApartment.h"

namespace
{
constexpr UINT_PTR transferHandler = 2;
LRESULT CALLBACK ReceiveProgress(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data)
{
    if (msg != WM_ZYL_PROGRESS)
        return DefSubclassProc(h, msg, wp, lp);
    auto &percent = reinterpret_cast<TransferView *>(data)->percent;
    percent = std::max(percent, std::clamp(int(wp), 0, 99));
    return 0;
}

std::wstring ActionLabel(const Operation &job)
{
    if (job.convert)
        return Tr(L"Конвертация");
    if (job.test)
        return job.options.text(L"TestArchive");
    if (job.repair)
        return job.options.text(L"RepairZip");
    if (job.change != Operation::Change::None)
        return Tr(L"Сохранение");
    return Tr(job.create ? L"Сжатие" : L"Распаковка");
}

// Задание живёт до закрытия диалога. Таймер никогда не ждёт завершения кодека.
template <class Surface>
void RunTransfer(HWND owner, Operation &job, Surface &dialog, bool converting, QuickTask *quick,
                 transfer::Activity &activity, const bool &closeRequested)
{
    TransferView view(job);
    std::optional<OperationQueue> local;
    auto &slots = quick ? quick->slots : local.emplace();
    ConflictView conflicts(dialog, job.options);
    auto queue = view.panel.DispatcherQueue();
    constexpr bool standalone = std::is_same_v<Surface, CommandPage>;
    if constexpr (standalone)
        view.panel.Width(NAN);
    std::future<void> work;
    ui::DispatcherTimer pulse;
    pulse.Interval(50ms);
    bool paused = false, resuming = false, started = false;
    Clock::time_point pausedAt;
    const bool early = quick && quick->work.valid();
    if (early)
    {
        view.start = quick->start;
        started = true;
    }
    dialog.Title(winrt::box_value(hstring(ActionLabel(job))));
    if constexpr (!standalone)
        dialog.CloseButtonText(Tr(L"Отмена"));
    dialog.Content(view.panel);
    dialog.PrimaryButtonText(job.options.text(L"Pause"));
    dialog.IsPrimaryButtonEnabled(false);
    auto togglePause = [&] {
        if (paused)
        {
            resuming = true;
            dialog.IsPrimaryButtonEnabled(false);
            return;
        }
        if (!OperationQueue::freeze(job.job.value, true))
        {
            view.Text(L"Current", job.options.text(L"PauseError"));
            return;
        }
        pausedAt = Clock::now();
        slots.release();
        paused = true;
        dialog.PrimaryButtonText(job.options.text(L"Resume"));
        view.Text(L"Remaining", job.options.text(L"Paused"));
    };
    auto cancel = [&] {
        if (view.cancelling || (started && !work.valid()))
            return;
        view.cancelling = true;
        SetEvent(job.cancel.value);
        conflicts.Answer(ConflictAction::Ask);
        dialog.IsPrimaryButtonEnabled(false);
        view.Text(L"Remaining", L"—");
        view.Text(L"Current", job.options.text(L"Cancelling"));
        if (paused)
            OperationQueue::freeze(job.job.value, false);
        TerminateJobObject(job.job.value, ERROR_CANCELLED);
    };
    winrt::event_token pause{}, closing{}, closed{};
    if constexpr (standalone)
        dialog.Bind(togglePause, [] {}, cancel, false);
    else
    {
        pause = dialog.PrimaryButtonClick([&](auto &&, controls::ContentDialogButtonClickEventArgs const &args) {
            args.Cancel(true);
            togglePause();
        });
        closing = dialog.Closing([&](auto &&, controls::ContentDialogClosingEventArgs const &args) {
            if (view.closing)
                return;
            args.Cancel(true);
            cancel();
        });
        closed = dialog.Closed([&](auto &&, auto &&) { queue.EnqueueEventLoopExit(); });
    }
    bool showDialog = standalone;
    auto tick = pulse.Tick([&](auto &&, auto &&) {
        try
        {
            auto state = paused    ? transfer::State::Paused
                         : started ? transfer::State::Running
                                   : transfer::State::Queued;
            auto duration =
                std::chrono::duration_cast<std::chrono::milliseconds>((paused ? pausedAt : Clock::now()) - view.start)
                    .count();
            auto current = view.panel.FindName(L"Current").as<controls::TextBlock>().Text();
            auto request = activity.Update(state, view.percent, current, duration,
                                           paused || OperationQueue::active(job.job.value));
            if (closeRequested || request == transfer::Request::Cancel)
                cancel();
            if (!view.cancelling && !resuming &&
                ((request == transfer::Request::Pause && !paused && OperationQueue::active(job.job.value)) ||
                 (request == transfer::Request::Resume && paused)))
                togglePause();
            if (!view.cancelling && (!started || resuming))
            {
                if (!slots.acquire())
                {
                    view.Text(L"Remaining", job.options.text(L"Queued"));
                    return;
                }
                view.Text(L"Remaining", Tr(L"Расчёт…"));
                if (resuming)
                {
                    resuming = false;
                    dialog.IsPrimaryButtonEnabled(true);
                    if (!OperationQueue::freeze(job.job.value, false))
                    {
                        slots.release();
                        view.Text(L"Remaining", job.options.text(L"PauseError"));
                        return;
                    }
                    paused = false;
                    view.start += Clock::now() - pausedAt;
                    dialog.PrimaryButtonText(job.options.text(L"Pause"));
                }
                else
                {
                    started = true;
                    view.start = Clock::now();
                    work = std::async(std::launch::async, [&] {
                        WorkerApartment apartment;
                        if (job.convert)
                            RepackArchive(owner, job);
                        else if (converting)
                            ConvertArchive(owner, job);
                        else if (job.create && !_wcsicmp(job.output.extension().c_str(), L".exe"))
                            PackSelfExtracting(owner, job);
                        else
                            Execute(owner, job);
                    });
                }
            }
            if (work.valid())
            {
                if (work.wait_for(0ms) != std::future_status::ready)
                {
                    if (!paused && !view.cancelling)
                    {
                        dialog.IsPrimaryButtonEnabled(OperationQueue::active(job.job.value));
                        if (early)
                        {
                            view.percent = quick->percent;
                            auto file = quick->CurrentFile();
                            if (!file.empty())
                                view.File(file);
                        }
                        view.Paint();
                    }
                    return;
                }
                work.get();
                slots.release();
                dialog.IsPrimaryButtonEnabled(false);
                if (!view.cancelling && job.error.empty() && (job.verified || !job.published.empty()))
                {
                    view.Paint(true);
                    view.closeAt = Clock::now() + (quick ? 0ms : 120ms);
                }
            }
            if (Clock::now() < view.closeAt)
                return;
        }
        catch (...)
        {
            if (work.valid())
            {
                SetEvent(job.cancel.value);
                conflicts.Answer(ConflictAction::Ask);
                if (paused)
                    OperationQueue::freeze(job.job.value, false);
                TerminateJobObject(job.job.value, ERROR_CANCELLED);
                view.cancelling = true;
                return;
            }
            job.error = winrt::to_message();
        }
        pulse.Stop();
        view.closing = true;
        if constexpr (standalone)
            queue.EnqueueEventLoopExit();
        else if (showDialog)
            dialog.Hide();
        else
            queue.EnqueueEventLoopExit();
    });
    auto resolve = [&](ConflictPrompt &prompt) {
        if constexpr (!standalone)
        {
            if (!queue.TryEnqueue([&] {
                    if (!showDialog && !view.cancelling)
                    {
                        try
                        {
                            dialog.ShowAsync();
                            showDialog = true;
                        }
                        catch (const winrt::hresult_error &e)
                        {
                            OutputDebugStringW(e.message().c_str());
                            cancel();
                        }
                    }
                }))
                return;
        }
        conflicts.Resolve(prompt, queue, job.cancel.value);
    };
    if (!early)
    {
        job.currentFile = [&](std::wstring_view name) { view.File(name); };
        job.resolveConflict = resolve;
    }
    winrt::check_bool(SetWindowSubclass(owner, ReceiveProgress, transferHandler, reinterpret_cast<DWORD_PTR>(&view)));
    try
    {
        if constexpr (!standalone)
        {
            if (!transfer::OfferStack() && !transfer::FocusCenter(activity.Id()))
            {
                dialog.ShowAsync();
                showDialog = true;
            }
        }
        if (early)
        {
            quick->Attach(resolve);
            work = std::move(quick->work);
        }
        pulse.Start();
        queue.RunEventLoop(winrt::Microsoft::UI::Dispatching::DispatcherRunOptions::QuitOnlyLocalLoop, nullptr);
    }
    catch (...)
    {
        RemoveWindowSubclass(owner, ReceiveProgress, transferHandler);
        throw;
    }
    RemoveWindowSubclass(owner, ReceiveProgress, transferHandler);
    job.currentFile = {};
    job.resolveConflict = {};
    pulse.Tick(tick);
    if constexpr (!standalone)
    {
        dialog.PrimaryButtonClick(pause);
        dialog.Closing(closing);
        dialog.Closed(closed);
    }
}
} // namespace

bool Shell::Progress(Operation &job, bool converting, QuickTask *quick, transfer::Activity *retry)
{
    if (packing || popup)
        return false;
    if (!retry && !job.create && job.source == archive)
        job.codePage = session.codePage;
    if (!job.job.value)
        InitJob(job);
    transfer::Activity own, repair;
    auto activity = retry ? retry : quick ? &quick->activity : &own;
    activity->Begin(job);
    auto began = Clock::now();
    auto finish = [&](transfer::State state) {
        activity->Finish(job, state,
                        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count());
    };
    packing = true;
    struct Reset
    {
        Shell &shell;
        bool batchConversion;
        ~Reset()
        {
            shell.popup = nullptr;
            shell.packing = false;
            if (!batchConversion && std::exchange(shell.closeRequested, false))
                PostMessageW(shell.hwnd, WM_CLOSE, 0, 0);
        }
    } reset{*this, job.convert};
    for (;;)
    {
        if (root.FindName(L"TaskBody"))
        {
            CommandPage page(root);
            RunTransfer(hwnd, job, page, converting, quick, *activity, closeRequested);
        }
        else
        {
            popup = controls::ContentDialog();
            popup.XamlRoot(root.XamlRoot());
            popup.RequestedTheme(root.ActualTheme());
            RunTransfer(hwnd, job, popup, converting, quick, *activity, closeRequested);
        }
        quick = nullptr;
        popup = nullptr;
        // Публикация уже завершилась. Последующее закрытие окна не меняет результат.
        if (job.convert && !job.published.empty())
            break;
        if (WaitForSingleObject(job.cancel.value, 0) != WAIT_TIMEOUT)
            return false;
        if (job.needsPassword)
        {
            job.needsPassword = false;
            activity->Update(transfer::State::Waiting, 0, L"", 0, false);
            if (!AskSecret(root, options, job.password))
                return false;
            job.error.clear();
            continue;
        }
        if (job.error.empty())
            break;
        if (retry)
        {
            finish(transfer::State::Failed);
            return false;
        }
        if (job.test && !_wcsicmp(job.source.extension().c_str(), L".zip") && job.password.empty())
        {
            const auto title = options.text(L"TestFailed");
            auto detail = job.error;
            if (detail.starts_with(title))
                detail.erase(0, title.size());
            auto start = detail.find(L"ERRORS:");
            if (start != detail.npos)
                detail.erase(0, start + 7);
            auto end = detail.find(L"exit status");
            if (end != detail.npos)
                detail.resize(end);
            auto firstChar = detail.find_first_not_of(L" \r\n\t");
            if (firstChar != detail.npos)
                detail.erase(0, firstChar);
            detail.resize(detail.find_last_not_of(L" \r\n\t") + 1);
            if (!ConfirmAction(root, title, detail + L"\n\n" + options.text(L"OfferRepair"),
                               options.text(L"RepairZip")))
            {
                finish(transfer::State::Failed);
                return false;
            }
            // Восстановление не должно унаследовать план проверки ZIP.
            finish(transfer::State::Cancelled);
            job.test = false;
            job.repair = true;
            activity = &repair;
            activity->Begin(job);
            began = Clock::now();
            job.error.clear();
            continue;
        }
        finish(transfer::State::Failed);
        AskUser(root, Tr(L"Ошибка операции"), PromptText(job.error));
        return false;
    }
    finish(job.verified || !job.published.empty() ? transfer::State::Done : transfer::State::Cancelled);
    if (!retry && job.verified)
        AskUser(root, options.text(L"TestArchive"), PromptText(options.text(L"TestPassed")));
    if (!retry && job.repair && !job.published.empty())
        AskUser(root, options.text(L"RepairZip"),
                PromptText(options.text(L"RepairCount") + std::to_wstring(job.recovered) + L"\n" +
                           options.text(L"RepairSkipped") + std::to_wstring(job.skipped) + L"\n\n" +
                           job.published.wstring()));
    return job.verified || !job.published.empty();
}

void Shell::StartTransfer(std::shared_ptr<Operation> job)
{
    if (!Progress(*job))
        return;
    if (!job->create)
    {
        if (Disk())
            Browse(directory);
        else if (job->source == archive)
            session.password = job->password;
        return;
    }
    CloseComposer();
    if (Disk())
    {
        if (volumes::Base(job->published).empty() && _wcsicmp(job->published.extension().c_str(), L".exe"))
            Open(job->published, job->password);
        else
            Browse(job->published.parent_path());
    }
    else
        item<controls::TextBlock>(L"Size").Text(job->published.filename().wstring());
}
