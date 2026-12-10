// Управляет согласием пользователя, отменой загрузки и передачей проверенного файла при выходе.
#include "UpdateWorkflow.h"
#include <commctrl.h>
#include <fstream>
#include <thread>
#include <winrt/base.h>

namespace {
template<class Work> auto Background(Work work)
{
    std::packaged_task task([work = std::move(work)] {
        winrt::init_apartment();
        return work();
    });
    auto result = task.get_future();
    std::thread(std::move(task)).detach();
    return result;
}

struct Transfer {
    std::atomic_bool cancel{};
    std::atomic_int percent{-1};
};
struct WaitView {
    std::function<bool()> done;
    bool completed{};
    Transfer &transfer;
};

HRESULT CALLBACK WaitCallback(HWND dialog, UINT event, WPARAM, LPARAM, LONG_PTR context)
{
    auto &view = *reinterpret_cast<WaitView *>(context);
    if (event == TDN_CREATED && view.transfer.percent < 0)
        SendMessageW(dialog, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 40);
    if (event == TDN_TIMER) {
        if (view.transfer.percent >= 0)
            SendMessageW(dialog, TDM_SET_PROGRESS_BAR_POS, view.transfer.percent, 0);
        if (view.done()) {
            view.completed = true;
            SendMessageW(dialog, TDM_CLICK_BUTTON, IDCANCEL, 0);
        }
    }
    return S_OK;
}

template<class T> bool Wait(HWND owner, const std::wstring &title, std::future<T> &result, Transfer &transfer)
{
    WaitView view{[&] { return result.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }, false, transfer};
    TASKDIALOGCONFIG config{sizeof(config)};
    config.hwndParent = owner;
    config.pszWindowTitle = L"Zyl";
    config.pszMainInstruction = title.c_str();
    config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    config.dwFlags = TDF_CALLBACK_TIMER | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW |
                     (transfer.percent < 0 ? TDF_SHOW_MARQUEE_PROGRESS_BAR : TDF_SHOW_PROGRESS_BAR);
    config.pfCallback = WaitCallback;
    config.lpCallbackData = reinterpret_cast<LONG_PTR>(&view);
    winrt::check_hresult(TaskDialogIndirect(&config, nullptr, nullptr, nullptr));
    transfer.cancel = !view.completed;
    return view.completed;
}

void Report(HWND owner, const Options &o, const std::wstring &detail)
{
    MessageBoxW(owner, (o.text(L"UpdateFailed") + L"\n\n" + detail).c_str(), L"Zyl", MB_ICONERROR);
}
}

void UpdateWorkflow::StartAutomatic(const Options &o)
{
#ifdef ZYL_STORE_BUILD
    return; // Обновления этого выпуска доставляет Microsoft Store.
#endif
    // При недоступном профиле пользователь по-прежнему может запустить проверку вручную.
    std::error_code ec;
    const auto cache = o.profile / L"Updates";
    fs::create_directories(cache, ec);
    if (ec) return;
    const auto now = fs::file_time_type::clock::now();
    const auto marker = cache / L"last-check";
    auto last = fs::last_write_time(marker, ec);
    if (!ec && last <= now && now - last < std::chrono::hours(24)) return;
    // Предыдущий мастер мог удерживать свой exe до выхода. Убираем только каталоги загрузчика.
    for (const auto &entry : fs::directory_iterator(cache, ec)) {
        auto path = entry.path();
        if (!path.filename().wstring().starts_with(L".zyl-{") || !entry.is_directory(ec)) continue;
        if (now - entry.last_write_time(ec) > std::chrono::hours(24)) {
            for (auto &file : fs::directory_iterator(path, ec))
                if (file.path().filename().wstring().starts_with(L"Zyl-") && file.path().extension() == L".exe")
                    fs::remove(file.path(), ec);
            fs::remove(path, ec);
        }
    }
    std::ofstream(marker, std::ios::trunc).put('\n');
    lookup = Background([] { return FindRelease(ZylVersion); });
}

void UpdateWorkflow::Check(HWND owner, const Options &o, bool manual)
{
#ifdef ZYL_STORE_BUILD
    return; // Обновления этого выпуска доставляет Microsoft Store.
#endif
    bool reportError = manual;
    try {
        if (ready) { PostMessageW(owner, WM_CLOSE, 0, 0); return; }
        if (!lookup.valid()) {
            if (!manual) return;
            lookup = Background([] { return FindRelease(ZylVersion); });
        }
        if (lookup.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            if (!manual) return;
            Transfer transfer;
            if (!Wait(owner, o.text(L"UpdateChecking"), lookup, transfer)) {
                lookup = {};
                return;
            }
        }
        auto release = lookup.get();
        if (release.version.empty()) {
            if (manual) MessageBoxW(owner, o.text(L"UpdateCurrent").c_str(), L"Zyl", MB_ICONINFORMATION);
            return;
        }
        auto prompt = o.text(L"UpdateOffer");
        prompt.replace(prompt.find(L"{0}"), 3, release.version);
        if (MessageBoxW(owner, prompt.c_str(), L"Zyl", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
        reportError = true;
        auto transfer = std::make_shared<Transfer>();
        transfer->percent = 0;
        auto download = Background([release, profile = o.profile, transfer] {
            return DownloadRelease(release, profile, transfer->percent, transfer->cancel);
        });
        if (!Wait(owner, o.text(L"UpdateDownload"), download, *transfer)) return;
        ready = download.get();
        PostMessageW(owner, WM_CLOSE, 0, 0);
    } catch (const winrt::hresult_error &e) {
        if (reportError) Report(owner, o, e.message().c_str());
    } catch (const std::exception &e) {
        if (reportError) Report(owner, o, Wide(e.what()));
    }
}
