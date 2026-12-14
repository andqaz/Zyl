// Восстанавливает очередь WinUI только по явному запросу пользователя.
// Снимки захватываются по одному, поэтому ошибка не блокирует остальные задания.
#include "Activity.h"
#include "Locale.h"
#include "Prompts.h"
#include "RetryPlan.h"
#include "Shell.h"

namespace
{
struct Attempt
{
    transfer::Snapshot row;
    std::shared_ptr<Operation> job;
    bool secret;
};

bool ReadPassword(const ui::FrameworkElement &root, Operation &job)
{
    if (!job.create || job.convert)
        return AskSecret(root, job.options, job.password);
    controls::StackPanel panel;
    panel.Spacing(8);
    controls::PasswordBox password, confirm;
    password.Header(winrt::box_value(hstring(Tr(L"Пароль"))));
    confirm.Header(winrt::box_value(hstring(Tr(L"Подтвердите пароль"))));
    panel.Children().Append(password);
    panel.Children().Append(confirm);
    if (AskUser(root, transfer::ArchivePath(job, false).filename().wstring(), panel, Tr(L"Повторить")) !=
        controls::ContentDialogResult::Primary)
        return false;
    if (password.Password().empty() || password.Password() != confirm.Password())
        throw winrt::hresult_invalid_argument(hstring(Tr(L"Пароли не совпадают.")));
    job.password = password.Password();
    password.Password(L"");
    confirm.Password(L"");
    return true;
}
} // namespace

void Shell::RetryOperations(const std::vector<transfer::Snapshot> &rows)
{
    using namespace transfer;
    std::vector<Attempt> attempts;
    std::wstring summary, errors;
    for (auto &row : rows)
    {
        if (row.state != State::Failed && row.state != State::Interrupted)
            continue;
        try
        {
            auto job = std::make_shared<Operation>();
            job->options = options;
            bool secret = LoadPlan(row.id, *job);
            if (job->convert)
                summary += std::wstring(Tr(L"Результат без пароля. Часть метаданных может быть потеряна.")) + L"\n";
            summary += job->extractSelection ? options.text(L"ExtractSelected")
                       : job->convert         ? Tr(L"Конвертация")
                       : job->test            ? options.text(L"TestArchive")
                       : job->repair          ? options.text(L"RepairZip")
                                              : Tr(job->create ? L"Сжатие" : L"Распаковка");
            summary += L"\n" + job->source.wstring();
            if (!job->selected.empty())
                summary += L"  (" + std::to_wstring(job->selected.size()) + L")";
            if (!job->test)
            {
                auto dest = job->extractSelection ? job->output
                            : job->create         ? ArchivePath(*job, false)
                            : job->output.empty() ? job->source.parent_path()
                                                  : job->output.parent_path();
                summary += L"\n→ " + dest.wstring();
            }
            summary += L"\n\n";
            attempts.push_back({row, job, secret});
        }
        catch (...)
        {
            errors += std::wstring(row.archive) + L"\n" + winrt::to_message() + L"\n";
        }
    }
    if (!attempts.empty())
    {
        controls::ScrollViewer scroll;
        scroll.MaxHeight(320);
        scroll.Content(PromptText(summary));
        if (AskUser(root, Tr(L"Запустить заново?"), scroll, Tr(L"Повторить")) != controls::ContentDialogResult::Primary)
            return;
    }
    for (auto &[row, op, secret] : attempts)
    {
        try
        {
            if (secret && !ReadPassword(root, *op))
                continue;
            InitJob(*op);
            Activity retry;
            if (!retry.Restart(row))
                continue;
            bool done = false;
            try
            {
                done = Progress(*op, false, nullptr, &retry);
            }
            catch (...)
            {
                retry.Finish(*op, State::Failed, 0);
                throw;
            }
            if (!done && !op->error.empty())
                errors += std::wstring(row.archive) + L"\n" + op->error + L"\n";
        }
        catch (...)
        {
            errors += std::wstring(row.archive) + L"\n" + winrt::to_message() + L"\n";
        }
        if (std::exchange(closeRequested, false))
        {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return;
        }
    }
    if (!errors.empty())
        Dialog(Tr(L"Ошибка операции"), errors);
    if (Disk() && !loading && errors.empty())
        Browse(directory);
}
