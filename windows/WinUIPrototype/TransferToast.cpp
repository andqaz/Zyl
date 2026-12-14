// Отображает сжатие и распаковку Проводника в центре уведомлений Windows без загрузки XAML.
// Когда нужен ответ пользователя, QuickTask продолжает то же задание в WinUI.
#include "../../shared/formats.h"
#include "../Progress/Volumes.h"
#include "../Progress/resource.h"
#include "Locale.h"
#include "QuickTask.h"
#include "TransferActivation.h"
#include "TransferStack.h"
#include <appmodel.h>
#include <memory>
#include <shlwapi.h>
#include <shobjidl.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Notifications.h>

namespace
{
using namespace winrt::Windows::UI::Notifications;
using namespace std::chrono_literals;
using winrt::hstring;
using winrt::Windows::Data::Xml::Dom::XmlDocument;

// У MSIX уже есть идентификатор. Portable получает только временную запись
// текущего сеанса Windows, не устанавливая ярлык или обработчик протокола.
ToastNotifier Notifier(const fs::path &home)
{
    UINT32 size = 0;
    if (GetCurrentPackageFullName(&size, nullptr) != APPMODEL_ERROR_NO_PACKAGE)
        return ToastNotificationManager::CreateToastNotifier();
    constexpr wchar_t id[] = L"Zyl.Desktop.Portable";
    HKEY key{};
    winrt::check_win32(RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\AppUserModelId\\Zyl.Desktop.Portable", 0,
                                       nullptr, REG_OPTION_VOLATILE, KEY_SET_VALUE, nullptr, &key, nullptr));
    std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)> close(key, RegCloseKey);
    auto set = [&](const wchar_t *name, const std::wstring &value) {
        winrt::check_win32(RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE *>(value.c_str()),
                                          DWORD((value.size() + 1) * sizeof(wchar_t))));
    };
    set(L"DisplayName", L"Zyl");
    set(L"IconUri", (home / L"Assets\\Zyl.png").wstring());

    winrt::check_hresult(SetCurrentProcessExplicitAppUserModelID(id));

    return ToastNotificationManager::CreateToastNotifier(id);
}

using transfer::ArchivePath;
void SetArchiveIcon(const XmlDocument &xml, const Operation &job, const fs::path &path)
{
    auto base = volumes::Base(path);
    auto type = zylFormatForPath(base.empty() ? path.c_str() : base.c_str());
    auto asset = std::wstring(type ? type->asset : L"Zyl") + L".png";
    std::wstring uri = L"ms-appx:///Assets/" + asset;
    UINT32 size = 0;
    if (GetCurrentPackageFullName(&size, nullptr) == APPMODEL_ERROR_NO_PACKAGE)
    {
        wchar_t url[4096]{};
        DWORD length = ARRAYSIZE(url);
        auto local = job.options.home / L"Assets" / asset;
        winrt::check_hresult(UrlCreateFromPathW(local.c_str(), url, &length, 0));
        uri = url;
    }
    xml.GetElementsByTagName(L"image").Item(0).as<winrt::Windows::Data::Xml::Dom::XmlElement>().SetAttribute(L"src",
                                                                                                             uri);
}

using Clock = std::chrono::steady_clock;
std::wstring Timing(Clock::time_point start, int progress, Clock::time_point end = Clock::now())
{
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
    auto duration = [](int64_t sec) {
        wchar_t text[48]{};
        if (sec >= 3600)
            swprintf_s(text, L"%lld:%02lld:%02lld", sec / 3600, sec / 60 % 60, sec % 60);
        else
            swprintf_s(text, L"%02lld:%02lld", sec / 60, sec % 60);
        return std::wstring(text);
    };
    std::wstring value =
        std::wstring(Tr(L"Прошло")) + L" " + (ms < 1000 ? std::to_wstring(ms) + L" " + Tr(L"мс") : duration(ms / 1000));
    if (progress > 0 && progress < 100 && ms >= 500)
        value += L"   ·   " + std::wstring(Tr(L"Осталось")) + L" " +
                 duration((ms * (100 - progress) + progress * 1000 - 1) / (progress * 1000));
    return value;
}

enum class Action
{
    Wait,
    Details,
    Cancel,
    Fallback,
    Dismissed
};
class TransferToast
{
    ToastNotifier notifier;
    std::wstring id;
    ToastNotification toast{nullptr};
    hstring tag = winrt::to_hstring(uint32_t(GetCurrentProcessId()));
    std::shared_ptr<std::atomic<Action>> action = std::make_shared<std::atomic<Action>>(Action::Wait);
    unsigned sequence{};
    std::wstring file;
    bool visible{}, custom{};

    // При подавлении всплывающей панели видимый баннер всё равно отражает всю очередь.
    std::wstring CurrentLabel()
    {
        if (transfer::StackVisible())
            return file;
        const auto rows = transfer::Activities();
        auto count = std::count_if(rows.begin(), rows.end(), [](const auto &row) {
            return row.Active() && (row.kind == transfer::Kind::Pack || row.kind == transfer::Kind::Extract);
        });
        if (count < 2)
            return file;
        return std::wstring(Tr(L"Задач")) + L" " + std::to_wstring(count) + L"   ·   " + file;
    }

    NotificationData Data(int value, const std::wstring &status)
    {
        NotificationData data;
        data.SequenceNumber(++sequence);
        auto values = data.Values();
        // XML ожидает десятичную точку независимо от региональных настроек.
        values.Insert(L"fraction",
                      value >= 100 ? L"1"
                                   : hstring(std::wstring(L"0.") + (value < 10 ? L"0" : L"") + std::to_wstring(value)));
        values.Insert(L"percent", std::to_wstring(value) + L" %");
        values.Insert(L"status", status);
        values.Insert(L"current", CurrentLabel());
        return data;
    }

  public:
    /// Создаёт отдельное уведомление на процесс, связывает кнопки с его активным заданием.
    explicit TransferToast(QuickTask &task, bool completed, bool waiting)
        : notifier(Notifier(task.job.options.home)), id(task.activity.Id()), file(Tr(L"Подготовка…"))
    {

        auto &job = task.job;
        // До первой отправки Windows может ещё не знать об идентификаторе Portable.
        try
        {
            if (notifier.Setting() != NotificationSetting::Enabled)
                return;
        }
        catch (const winrt::hresult_error &e)
        {
            if (e.code() != HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
                throw;
        }

        custom = transfer::OfferStack();
        if (completed)
            return;
        XmlDocument xml;
        xml.LoadXml(
            LR"(<toast duration="long"><visual><binding template="ToastGeneric"><image placement="appLogoOverride"/><text hint-maxLines="2"/><progress title="{current}" value="{fraction}" valueStringOverride="{percent}" status="{status}"/></binding></visual><actions><action arguments="details" content=""/><action arguments="cancel" content=""/></actions><audio silent="true"/></toast>)");
        auto archive = ArchivePath(job, false);
        SetArchiveIcon(xml, job, archive);
        xml.SelectSingleNode(L"//text").InnerText(std::wstring(Tr(job.create ? L"Сжатие" : L"Распаковка")) + L" · " +
                                                  archive.filename().wstring());
        auto buttons = xml.GetElementsByTagName(L"action");
        buttons.Item(0).Attributes().GetNamedItem(L"content").NodeValue(winrt::box_value(hstring(Tr(L"Сведения"))));
        buttons.Item(1)
            .Attributes()
            .GetNamedItem(L"content")
            .NodeValue(winrt::box_value(hstring(job.options.text(L"Cancel"))));
        // Упакованное приложение Windows может активировать отдельным процессом.
        // Явно направляем обе кнопки и нажатие на сам баннер в исходное задание.
        const bool routed = transfer::Routed();
        if (routed)
        {
            auto top = xml.DocumentElement();
            top.SetAttribute(L"activationType", L"protocol");
            top.SetAttribute(L"launch", transfer::Uri(id, false));
            for (unsigned i = 0; i < 2; ++i)
            {
                auto button = buttons.Item(i).as<winrt::Windows::Data::Xml::Dom::XmlElement>();
                button.SetAttribute(L"activationType", L"protocol");
                button.SetAttribute(L"arguments", transfer::Uri(id, i == 1));
            }
        }
        auto first = task.CurrentFile();
        if (!first.empty())
            file = fs::path(first).filename().wstring();
        Show(xml, Data(task.percent, waiting ? job.options.text(L"Queued") : Timing(task.start, task.percent)), custom);
    }

  private:
    void Show(const XmlDocument &xml, const NotificationData &data, bool silent)
    {
        toast = ToastNotification(xml);
        toast.Tag(tag);
        toast.Group(L"transfer");
        toast.ExpiresOnReboot(true);
        toast.Data(data);
        toast.Dismissed([state = action](auto &&, ToastDismissedEventArgs const &args) {
            if (args.Reason() == ToastDismissalReason::UserCanceled)
            {
                auto expected = Action::Wait;
                state->compare_exchange_strong(expected, Action::Dismissed);
            }
        });
        if (!transfer::Routed())
            toast.Activated([state = action](auto &&, winrt::Windows::Foundation::IInspectable const &event) {
                auto args = event.try_as<ToastActivatedEventArgs>();
                state->store(args && args.Arguments() == L"cancel" ? Action::Cancel : Action::Details);
            });
        toast.Failed([state = action](auto &&, ToastFailedEventArgs const &args) {
            OutputDebugStringW(winrt::hresult_error(args.ErrorCode()).message().c_str());
            state->store(Action::Fallback);
        });
        toast.SuppressPopup(silent);
        notifier.Show(toast);
        visible = true;
    }

  public:
    /// Возвращает запрос перехода в диалог при отключённых или недоступных уведомлениях.
    Action Poll() const
    {
        if (!visible)
            return Action::Fallback;
        auto value = action->load();
        if (value == Action::Details)
            action->store(Action::Dismissed);
        return value;
    }
    void File(const std::wstring &name)
    {
        file = fs::path(name).filename().wstring();
    }
    /// Обновляет существующий индикатор без новых баннеров и звука.
    void Update(int value, const std::wstring &current, Clock::time_point start)
    {

        auto data = Data(value, current.empty() ? Timing(start, value) : current);
        if (!toast.SuppressPopup() && transfer::StackVisible())
        {
            // Windows не позволяет менять свойства уже показанного баннера.
            // Заменяем его новой записью с тем же тегом в истории уведомлений.
            auto xml = toast.Content();
            notifier.Hide(toast);
            Show(xml, data, true);
            return;
        }
        auto status = notifier.Update(data, tag, L"transfer");
        if (status != NotificationUpdateResult::Succeeded)
        {
            auto expected = Action::Wait;
            action->compare_exchange_strong(expected, status == NotificationUpdateResult::NotificationNotFound
                                                          ? Action::Dismissed
                                                          : Action::Fallback);
        }
    }
    /// Убирает устаревшие кнопки и оставляет краткое подтверждение завершения.
    void Complete(const Operation &job, Clock::time_point start, Clock::time_point end)
    {
        XmlDocument xml;
        xml.LoadXml(
            LR"(<toast><visual><binding template="ToastGeneric"><image placement="appLogoOverride"/><text hint-maxLines="2"/><text/></binding></visual><audio silent="true"/></toast>)");
        auto archive = ArchivePath(job, true);
        SetArchiveIcon(xml, job, archive);
        auto lines = xml.GetElementsByTagName(L"text");
        lines.Item(0).InnerText(std::wstring(Tr(job.create ? L"Архив создан" : L"Архив распакован")) + L" · " +
                                archive.filename().wstring());
        std::error_code ec;
        auto size = fs::file_size(archive, ec);
        auto info = Timing(start, 100, end);
        if (!ec)
            info += L"   ·   " + std::wstring(Tr(L"Размер")) + L" " + LocalSize(size);
        lines.Item(1).InnerText(info);
        if (transfer::Routed())
        {
            xml.DocumentElement().SetAttribute(L"activationType", L"protocol");
            xml.DocumentElement().SetAttribute(L"launch", transfer::Uri(id, false));
        }
        ToastNotification done(xml);
        done.Tag(tag);
        done.Group(L"transfer");
        done.ExpirationTime(winrt::clock::now() + 30min);
        done.SuppressPopup(custom || transfer::StackVisible());
        notifier.Show(done);
        visible = false;
    }
    ~TransferToast()
    {
        if (visible)
            try
            {
                notifier.Hide(toast);
            }
            catch (const winrt::hresult_error &e)
            {
                OutputDebugStringW(e.message().c_str());
            }
    }
};
} // namespace

bool QuickTask::NotifyTransfer(bool completed)
{
    try
    {
        if (completed)
            activity.Finish(job, transfer::State::Done,
                            std::chrono::duration_cast<std::chrono::milliseconds>(finishedAt - start).count());
        MSG progress{};
        while (PeekMessageW(&progress, receiver, WM_ZYL_PROGRESS, WM_ZYL_PROGRESS, PM_REMOVE))
            DispatchMessageW(&progress);
        TransferToast notification(*this, completed, !work.valid());
        if (completed)
        {
            notification.Complete(job, start, finishedAt);
            return true;
        }
        bool paused = false, resuming = false;
        auto pausedAt = Clock::now();
        auto next = Clock::now() + 300ms;
        while (!work.valid() || work.wait_for(40ms) != std::future_status::ready)
        {
            MSG msg{};
            for (int i = 0; i < 128 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); ++i)
            {
                if (msg.message == WM_QUIT)
                {
                    SetEvent(job.cancel.value);
                    if (paused)
                        OperationQueue::freeze(job.job.value, false);
                    TerminateJobObject(job.job.value, ERROR_CANCELLED);
                    if (work.valid())
                        work.wait();
                    return true;
                }
                DispatchMessageW(&msg);
            }
            auto action = notification.Poll();
            auto now = Clock::now();
            auto elapsed =
                work.valid()
                    ? std::chrono::duration_cast<std::chrono::milliseconds>((paused ? pausedAt : now) - start).count()
                    : 0;
            auto state = paused         ? transfer::State::Paused
                         : work.valid() ? transfer::State::Running
                                        : transfer::State::Queued;
            if (awaitingChoice)
                state = transfer::State::Waiting;
            auto current = CurrentFile();
            auto request =
                activity.Update(state, percent, current, elapsed, paused || OperationQueue::active(job.job.value));
            if (action == Action::Cancel || request == transfer::Request::Cancel)
            {
                SetEvent(job.cancel.value);
                if (paused)
                    OperationQueue::freeze(job.job.value, false);
                TerminateJobObject(job.job.value, ERROR_CANCELLED);
                if (work.valid())
                    work.wait();
                activity.Finish(job, transfer::State::Cancelled, elapsed);
                return true;
            }
            if (action == Action::Details)
                transfer::LaunchCenter(activity.Id());
            if (awaitingChoice || action == Action::Fallback)
            {
                if (paused)
                    OperationQueue::freeze(job.job.value, false);
                return false;
            }
            if (request == transfer::Request::Pause && !paused && OperationQueue::active(job.job.value) &&
                OperationQueue::freeze(job.job.value, true))
            {
                paused = true;
                pausedAt = now;
                slots.release();
            }
            if (request == transfer::Request::Resume && paused)
                resuming = true;
            if (resuming && slots.acquire())
            {
                if (OperationQueue::freeze(job.job.value, false))
                {
                    start += now - pausedAt;
                    paused = false;
                }
                else
                    slots.release();
                resuming = false;
            }
            if (paused)
            {
                if (action == Action::Wait && now >= next)
                {
                    notification.Update(percent, job.options.text(L"Paused"), start);
                    next = now + 1s;
                }
                continue;
            }
            if (!current.empty())
                notification.File(current);
            if (!work.valid())
            {
                if (slots.acquire())
                    Start();
                else
                    Sleep(40);
                continue;
            }

            if (action == Action::Wait && now >= next)
            {
                notification.Update(percent, L"", start);
                next = now + 300ms;
            }
        }
        if (WaitForSingleObject(job.cancel.value, 0) == WAIT_OBJECT_0)
        {
            activity.Finish(job, transfer::State::Cancelled,
                            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
            return true;
        }
        if (!job.error.empty() || job.needsPassword || job.published.empty())
            return false;
        activity.Finish(job, transfer::State::Done,
                        std::chrono::duration_cast<std::chrono::milliseconds>(finishedAt - start).count());
        completed = true;
        if (notification.Poll() == Action::Wait)
            notification.Complete(job, start, finishedAt);
        return true;
    }
    catch (const winrt::hresult_error &e)
    {
        OutputDebugStringW(e.message().c_str());
        if (work.valid())
            OperationQueue::freeze(job.job.value, false);
        return completed;
    }
}
