// Адаптер команд WinUI к общему ядру операций Zyl и диалогам прогресса.
// Не держит пароль в командной строке. Изменения выполняются через проверяемую копию.
#include "../Desktop/ExtractSelection.h"
#include "Locale.h"
#include "Prompts.h"
#include "Shell.h"

void Shell::Guard(std::function<void()> action)
{
    if (busy || packing || loading || popup)
        return;
    busy = true;
    try
    {
        action();
    }
    catch (const winrt::hresult_error &e)
    {
        Dialog(Tr(L"Ошибка операции"), e.message());
    }
    catch (const std::exception &e)
    {
        Dialog(Tr(L"Ошибка операции"), Wide(e.what()));
    }
    ReleaseInputs();
    busy = false;
}

void Shell::OpenNew(const fs::path &path)
{
    if (path.empty() || loading || !CanLeave())
        return;
    Open(path);
}

bool Shell::Password()
{
    return AskSecret(root, options, session.password);
}

std::vector<std::wstring> Shell::Selection()
{
    std::vector<std::wstring> result;
    if (!visible || loading)
        return result;
    for (auto obj : list.SelectedItems())
    {
        const auto &entry = visible->rows.at(winrt::unbox_value<uint32_t>(obj));
        result.push_back(entry.folder ? visible->prefix + entry.name : entry.name);
    }
    return result;
}

void Shell::Extract(bool all)
{
    auto paths = all ? std::vector<std::wstring>{} : Selection();
    auto dest = Pick(hwnd, true, false);
    if (dest.empty())
        return;
    if (!paths.empty())
    {
        auto op = PlanSelection(options, session, catalog->entries, visible->prefix, paths, dest);
        // Путь вложенного архива принадлежит только открытому сеансу.
        if (!parents.empty())
            op->selected.clear();
        StartTransfer(op);
        return;
    }
    auto job = std::make_shared<Operation>();
    job->options = options;
    job->source = archive;
    job->output = dest / archive.filename();
    job->password = session.password;
    StartTransfer(job);
}
