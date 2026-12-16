// Фоновое создание проверенного ZIP через ядро и публикация в WinUI.
// Временный каталог расположен рядом с архивом и удаляется при отмене,
// ошибке декодера или завершении замены.
#include "../Desktop/Process.h"
#include "Shell.h"
#include "Locale.h"
#include "Prompts.h"
#include "WorkerApartment.h"
#include "ZIPCommit.h"
#include <fstream>

namespace
{
struct UpdateStage
{
    fs::path path;
    bool preserve{};
    ~UpdateStage()
    {
        if (preserve || path.empty())
            return;
        std::error_code error;
        fs::remove_all(path, error);
        if (error)
            OutputDebugStringW(path.c_str());
    }
};

void WriteRequest(const fs::path &path, const std::string &data)
{
    std::ofstream output;
    output.exceptions(std::ios::failbit | std::ios::badbit);
    output.open(path, std::ios::binary);
    output << data;
    output.close();
}
}

void Shell::ApplyZIPChanges(const fs::path &dir, std::shared_ptr<const fs::path> plan, std::string selection)
{
    auto source = archive;
    auto stage = std::make_shared<UpdateStage>();
    stage->path = Workspace(source.parent_path());
    auto candidate = stage->path / L"updated.zip";
    controls::StackPanel panel;
    panel.Spacing(12);
    panel.Children().Append(PromptText(source.filename().wstring()));
    controls::ProgressBar progress;
    progress.IsIndeterminate(true);
    panel.Children().Append(progress);
    ShowDialog(Tr(L"Сохранение"), panel);
    popup.CloseButtonText(Tr(L"Отмена"));
    auto queue = root.DispatcherQueue();
    auto worker = std::make_shared<std::jthread>(
        [this, queue, weak = winrt::make_weak(popup), source, dir, candidate, stage, exe = options.home / L"zyl.exe",
         plan = std::move(plan), selection = std::move(selection)](std::stop_token stop) {
            std::wstring error;
            try
            {
                WorkerApartment apartment;
                WriteRequest(stage->path / L"selection.json", selection);
                Command(exe, {L"update-zip", source.wstring(), dir.wstring(), (*plan / L"update.plan").wstring(), L"selection.json",
                              candidate.wstring()}, stage->path, L"", stage->path / L"result", nullptr, UINT64_MAX, stop);
            }
            catch (const std::exception &e)
            {
                error = Wide(e.what());
            }
            catch (...)
            {
                error = winrt::to_message();
            }
            if (stop.stop_requested())
                return;
            queue.TryEnqueue([this, weak, source, candidate, stage, stop, error = std::move(error)]() mutable {
                auto dialog = weak.get();
                if (!dialog || stop.stop_requested() || popup != dialog)
                    return;
                if (error.empty())
                {
                    if (source != archive || archiveLocks.empty() || !Editable())
                        error = options.text(L"UpdateLocked");
                    else
                    {
                        // До этого момента исходник защищён от удаления и записи.
                        auto &lock = *archiveLocks.back();
                        auto backup = stage->path / L"original.zip";
                        lock.reset();
                        auto result = zipcommit::Commit(source, candidate, backup);
                        stage->preserve = result.preserve;
                        lock.value = CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                                 FILE_ATTRIBUTE_NORMAL, nullptr);
                        if (result.error)
                            error = winrt::hresult_error(HRESULT_FROM_WIN32(result.error)).message();
                        else if (lock.value == INVALID_HANDLE_VALUE)
                        {
                            stage->preserve = true;
                            error = winrt::hresult_error(HRESULT_FROM_WIN32(GetLastError())).message();
                        }
                        if (stage->preserve)
                            error += L"\n\n" + std::wstring(Tr(L"Исходный архив")) + L"\n" + backup.wstring();
                    }
                }
                dialog.Closed([this, source, error](auto &&, auto &&) {
                    root.DispatcherQueue().TryEnqueue([this, source, error] {
                        Guard([&] {
                            if (source != archive)
                                return;
                            if (archiveLocks.empty() || archiveLocks.back()->value == INVALID_HANDLE_VALUE)
                            {
                                Browse(directory);
                                if (!error.empty())
                                    Dialog(Tr(L"Ошибка операции"), error);
                                return;
                            }
                            if (!error.empty())
                                Dialog(Tr(L"Ошибка операции"), error);
                            else
                                Open(source, L"", session.codePage, {}, L"");
                        });
                    });
                });
                dialog.Hide();
            });
        });
    popup.Closing([worker](auto &&, auto &&) { worker->request_stop(); });
}
